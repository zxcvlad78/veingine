#include "placement_input.hpp"
#include <string.h>
namespace veingine::examples::veinbash::remote {
bool placement_bind(PlacementInput *out,const ClientAssets &assets,const char *player){
    if(!out||!player)return false;
    const auto *c=client_content(assets);const auto *match=client_match_config(assets);const auto *economy=client_economy(assets);
    if(!c||!match||!economy)return false;
    for(uint32_t i=0;i<match->player_count;++i)if(!strcmp(match->players[i].id,player)){
        uint32_t start{};if(!content_find_start(*c,match->players[i].start,&start)||c->starts[start].building>=c->building_count)return false;
        *out={c,economy,c->starts+start,0,PlacementMode::none,0,server::RemoteOrderState::unknown};return true;
    }
    return false;
}
bool placement_pending(const PlacementInput &v){return v.sequence!=0;}
bool placement_begin(PlacementInput &v,PlacementMode mode){
    if(!v.start||placement_pending(v))return false;
    if(mode==PlacementMode::headquarters){v.mode=mode;return true;}
    if(mode!=PlacementMode::site){v.mode=PlacementMode::none;return false;}
    const auto count=v.economy->plan_count;
    if(!count)return false;
    uint32_t candidate=v.mode==PlacementMode::site?(v.plan+1)%count:0;
    for(uint32_t i=0;i<count;++i,candidate=(candidate+1)%count){
        const auto &plan=v.economy->plans[candidate];uint32_t definition{};
        if(plan.construction_ns&&plan.construction_input_count&&content_find_building(*v.content,plan.prefab,&definition)&&definition!=v.start->building){
            v.plan=candidate;v.mode=mode;return true;
        }
    }
    return false;
}
const char *placement_prefab(const PlacementInput &v){
    if(v.mode==PlacementMode::headquarters)return v.content->buildings[v.start->building]->id;
    if(v.mode==PlacementMode::site&&v.plan<v.economy->plan_count)return v.economy->plans[v.plan].prefab;
    return nullptr;
}
bool placement_queue(PlacementInput &v,server::RemoteService *client,float x,float z){
    const auto *prefab=placement_prefab(v);PortablePlacementRequest request{};
    if(!prefab||strlen(prefab)>=sizeof(request.prefab)||placement_pending(v))return false;
    strcpy(request.prefab,prefab);strcpy(request.key,immediate_key(v.mode==PlacementMode::headquarters?IMMEDIATE_FOUND:IMMEDIATE_PLACE_SITE));
    request.x=x;request.z=z;
    if(!server::remote_place(client,request,&v.sequence))return false;
    v.mode=PlacementMode::none;v.reported=server::RemoteOrderState::unknown;return true;
}
const server::ProjectedEntity *placement_headquarters(const PlacementInput &v,const server::Projection &p){
    if(!v.start)return nullptr;
    const auto *prefab=v.content->buildings[v.start->building]->id;
    for(uint32_t i=0;i<p.count;++i){const auto &row=p.current[i];if(row.owned&&row.building&&row.finished&&!strcmp(row.render.prefab,prefab))return p.current+i;}
    return nullptr;
}
const char *placement_poll(PlacementInput &v,const server::RemoteService *client){
    if(!placement_pending(v))return nullptr;
    const auto state=server::remote_order_result(client,v.sequence).state;
    if(state==v.reported)return nullptr;
    v.reported=state;
    switch(state){
    case server::RemoteOrderState::queued:return "Placement queued";
    case server::RemoteOrderState::sent:return "Placement awaiting authority";
    case server::RemoteOrderState::accepted:return "Placement accepted, awaiting authoritative snapshot";
    case server::RemoteOrderState::reconciled:v.sequence=0;return "Placement confirmed by authority";
    case server::RemoteOrderState::rejected:v.sequence=0;return "Placement rejected: choose visible, clear ground and an available building";
    case server::RemoteOrderState::abandoned:v.sequence=0;return "Placement result unavailable; never automatically retried";
    default:return nullptr;
    }
}
}
