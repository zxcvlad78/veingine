#include "haul_input.hpp"
#include <string.h>
namespace veingine::examples::veinbash::remote {
namespace {
bool owned_stock(const server::ProjectedEntity *row,bool finished){
    return row&&row->owned&&row->building&&row->has_stock&&(!finished||row->finished);
}
const char *candidate(const HaulInput &h){
    return h.content&&h.resource<h.content->resource_count?h.content->resources[h.resource]->id:nullptr;
}
void next(HaulInput &h){
    h.outstanding=false;
    if(!h.remaining||!--h.remaining){h.state=HaulState::empty;return;}
    h.resource=(h.resource+1)%h.content->resource_count;
}
}
bool haul_select(HaulInput &h,const Content &content,const server::Projection &p,uint64_t source,bool cycle){
    if(!source||!content.resource_count||!owned_stock(server::projection_find(p,source),true))return false;
    const bool same=h.content==&content&&h.source==source&&h.resource<content.resource_count;
    const uint32_t index=same?(cycle?(h.resource+1)%content.resource_count:h.resource):0;
    h={&content,source,0,0,index,content.resource_count,HaulState::searching,false};return true;
}
template<class Client>bool haul_poll_owner(HaulInput &h,Client *client){
    if(h.state==HaulState::none)return false;
    const auto *p=server::remote_projection(client);
    if(!p||!owned_stock(server::projection_find(*p,h.source),true)){
        h.source=h.quantity=h.tick=0;h.state=HaulState::none;h.outstanding=false;return true;
    }
    if(h.state!=HaulState::searching)return false;
    using server::RemoteStockState;
    const auto result=server::remote_stock_result(client);
    if(result.state==RemoteStockState::queued||result.state==RemoteStockState::sent)return false;
    if(h.outstanding){
        h.outstanding=false;
        const auto *key=candidate(h);
        if(result.state!=RemoteStockState::ready||result.building!=h.source||!key||strcmp(result.resource,key)){
            h.state=HaulState::denied;return true;
        }
        if(result.quantity){
            h.quantity=result.quantity;h.tick=result.tick;h.state=HaulState::ready;return true;
        }
        next(h);if(h.state==HaulState::empty)return true;
    }
    const auto *key=candidate(h);
    if(!key||!server::remote_stock_request(client,h.source,key)){h.state=HaulState::denied;return true;}
    h.outstanding=true;return false;
}
bool haul_poll(HaulInput &h,server::RemoteClient *client){return haul_poll_owner(h,client);}
bool haul_poll(HaulInput &h,server::RemoteService *client){return haul_poll_owner(h,client);}
const char *haul_resource(const HaulInput &h){return h.state==HaulState::ready?candidate(h):nullptr;}
bool haul_intent(const HaulInput &h,const server::Projection &p,uint64_t destination,PortableOrderRequest *out){
    const auto *key=haul_resource(h);
    if(!out||!key||!h.quantity||!destination||destination==h.source||strlen(key)>=sizeof(out->resource)||
       !owned_stock(server::projection_find(p,h.source),true)||!owned_stock(server::projection_find(p,destination),false))return false;
    out->source=h.source;out->target=destination;out->quantity=h.quantity;strcpy(out->resource,key);return true;
}
}
