#include "order_input.hpp"
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash::remote {
namespace {
bool delivery_target(const server::ProjectedEntity *row){return row&&row->owned&&row->building&&row->finished&&row->has_stock;}
}
ContextOrderStatus context_order(const server::Projection &p,uint64_t actor,const HaulInput &haul,uint64_t *delivery,
                                 const ContextOrderPick &pick,PortableOrderRequest *out){
    if(!out||!delivery)return ContextOrderStatus::target;
    *out={};const auto *selected=server::projection_find(p,actor);
    if(!selected||!selected->owned||!selected->movable)return ContextOrderStatus::actor;
    PortableOrderRequest request{};request.actor=actor;request.append=pick.append;
    OrderKind kind=ORDER_MOVE;const auto *building=server::projection_find(p,pick.own);
    if(pick.haul){
        kind=ORDER_HAUL;
        if(!haul_intent(haul,p,pick.own,&request))return ContextOrderStatus::stock;
    }else if(pick.hostile){
        const auto *target=server::projection_find(p,pick.hostile);
        if(!target||target->owned||!target->movable)return ContextOrderStatus::target;
        kind=ORDER_ATTACK;request.target=target->id;
    }else if(building&&building->owned&&building->building&&!building->finished){
        kind=ORDER_CONSTRUCT;request.target=building->id;
    }else if(pick.deposit){
        const auto *deposit=server::projection_find_deposit(p,pick.deposit);
        if(!deposit||!deposit->render.remaining)return ContextOrderStatus::target;
        if(!delivery_target(server::projection_find(p,*delivery))){
            uint64_t one{};uint32_t count=0;
            for(uint32_t i=0;i<p.count;++i)if(delivery_target(p.current+i)){one=p.current[i].id;++count;}
            *delivery=count==1?one:0;
        }
        if(!*delivery)return ContextOrderStatus::delivery;
        kind=ORDER_GATHER;request.source=deposit->id;request.target=*delivery;
    }else {
        if(!pick.ground||!isfinite(pick.x)||!isfinite(pick.z))return ContextOrderStatus::ground;
        request.x=pick.x;request.z=pick.z;
    }
    const auto *key=order_key(kind);if(!key||strlen(key)>=sizeof(request.key))return ContextOrderStatus::target;
    strcpy(request.key,key);*out=request;return ContextOrderStatus::ready;
}
}
