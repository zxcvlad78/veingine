#include "simulation/actors/mobility.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/orders.hpp"
#include "simulation/order_checkpoint.hpp"
#include "simulation/actors/route_checkpoint_monitor.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
struct Pending { OrderCommand command; uint64_t ticket; };
struct Queue {
    ecs::EcsEntity owner;
    OrderCommand active;
    RouteHandle route;
    uint32_t head,count;
    uint32_t native_status;
    uint64_t retry_ns,storage_wait_ns;
    RouteProgressTracker progress;AccessRetryHistory failed_access;
    OrderStatus last;
    bool running,storage_waiting,terminal_valid;
    OrderKind terminal_kind;OrderStatus terminal_status;uint32_t terminal_native_status;
};
struct Ready { ecs::EcsEntity entity; uint64_t ticket,priority; };
static_assert(alignof(Queue)>=alignof(Pending)&&sizeof(Queue)%alignof(Pending)==0);
Pending *entries(Queue *q){return reinterpret_cast<Pending *>(q+1);}
}
struct Orders {
    World *world;
    Actors *actors;
    Logistics *logistics;
    Construction *construction;
    Combat *combat;
    ecs::EcsComponent component;
    uint32_t actors_capacity,pending_capacity;
    size_t stride;
    uint64_t ticket,blocked_retry_ns;
    Ready *ready;
    ecs::EcsEntity *group;
    uint32_t *seen; // actor handle index, command-local generation stamp
    uint32_t stamp;
};
namespace {
template<typename T>const T *get(const Orders *o,ecs::EcsEntity e,ecs::EcsComponent c){
    return static_cast<const T *>(ecs::ecs_get_const(o->world->ecs,e,c));
}
Queue *queue(const Orders *o,ecs::EcsEntity e){
    return static_cast<Queue *>(ecs::ecs_get(o->world->ecs,e,o->component));
}
bool owned(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e){
    return world_motion(*o->world,e)&&world_alive(*o->world,e)&&world_owner(*o->world,e)==owner&&get<Player>(o,owner,o->world->player);
}
bool building(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e){
    return ecs::ecs_has(o->world->ecs,e,o->world->footprint)&&world_alive(*o->world,e)&&world_owner(*o->world,e)==owner;
}
// Local native behaviour registration, not a network or Lua contract. Each
// descriptor owns its authorization, actual subsystem call, observation,
// retry policy and preserved task channel. No string comparison in a tick.
enum TaskChannel : uint8_t { TASK_NONE,TASK_LOGISTICS,TASK_CONSTRUCTION,TASK_COMBAT };
using Authorize=bool (*)(const Orders *,ecs::EcsEntity,ecs::EcsEntity,const OrderCommand &,CombatVisible,void *,bool);
using Dispatch=bool (*)(Orders *,ecs::EcsEntity,ecs::EcsEntity,const OrderCommand &,CombatVisible,void *,uint32_t *,bool *,bool *);
using GroupDispatch=ActorStatus (*)(Orders *,ecs::EcsEntity,const ecs::EcsEntity *,uint32_t,const OrderCommand &);
using Observe=bool (*)(Orders *,ecs::EcsEntity,Queue &,uint64_t);
struct OrderHandler {
    OrderKind kind; // checked temporary enum adapter, not protocol identity
    const char *key;
    Authorize authorize;
    Dispatch dispatch;
    GroupDispatch group;
    Observe observe;
    bool (*retryable)(uint32_t);
    TaskChannel keep;
    bool append,running;
};
const OrderHandler *handler(OrderKind);
bool authorize_move(const Orders *o,ecs::EcsEntity,ecs::EcsEntity,const OrderCommand &c,CombatVisible,void *,bool){
    uint32_t cell{};return map_world_to_cell(o->world->map,c.x,c.z,&cell);
}
bool authorize_storage(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity,const OrderCommand &c,CombatVisible,void *,bool){
    return building(o,owner,c.target);
}
bool authorize_gather(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity actor,const OrderCommand &c,CombatVisible visible,void *context,bool accepting){
    uint64_t left{};return (!accepting||!visible||visible(context,owner,c.source))&&building(o,owner,c.target)&&
        inventory_deposit_remaining(logistics_inventory(o->logistics),c.source,&left)&&
        (world_physical_inventory(*o->world,actor)?logistics_gather_tool_available(o->logistics,actor,c.source):left>0);
}
bool authorize_haul(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity,const OrderCommand &c,CombatVisible,void *,bool){
    return building(o,owner,c.source)&&building(o,owner,c.target)&&(c.source != c.target)&&
        c.amount.quantity&&c.amount.resource<o->world->content->resource_count;
}
bool authorize_attack(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &c,CombatVisible visible,void *context,bool){
    const auto *b=get<Owner>(o,c.target,o->world->owner);
    const auto *d=world_attack(*o->world,e);
    return b&&world_motion(*o->world,c.target)&&get<Player>(o,b->owner,o->world->player)&&
           world_health(*o->world,e)>0&&world_health(*o->world,c.target)>0&&b->owner!=owner&&d&&
           d->period_ns&&d->impact_ns&&d->impact_ns<=d->period_ns&&isfinite(d->damage)&&d->damage>0&&(!o->world->anatomy||anatomy_attack_scale(*o->world,e)>0)&&isfinite(d->reach)&&d->reach>0&&
           (!visible||visible(context,owner,c.target));
}
bool authorize_construct(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity,const OrderCommand &c,CombatVisible,void *,bool){
    ConstructionTask t{};return building(o,owner,c.target)&&construction_task(o->construction,c.target,&t)&&t.phase!=CONSTRUCTION_COMPLETE;
}
bool authorize_stop(const Orders *,ecs::EcsEntity,ecs::EcsEntity,const OrderCommand &,CombatVisible,void *,bool){return true;}
bool valid(const Orders *o,const OrderHandler &h,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &c,
           CombatVisible visible,void *context,bool accepting=true){
    return owned(o,owner,e)&&h.authorize(o,owner,e,c,visible,context,accepting);
}
bool cancel_other(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,TaskChannel keep){
    if(keep!=TASK_CONSTRUCTION&&construction_cancel_worker(o->construction,owner,e,false)!=CONSTRUCTION_OK)return false;
    if(keep!=TASK_LOGISTICS&&logistics_cancel(o->logistics,owner,e,false)!=LOGISTICS_OK)return false;
    if(keep!=TASK_COMBAT&&combat_cancel(o->combat,owner,e,false)!=COMBAT_OK)return false;
    return true;
}
void activate(Orders *o,ecs::EcsEntity e,Queue &q,const OrderHandler &h,const OrderCommand &c,uint32_t native){
    q.active=c;q.running=h.running;q.native_status=native;q.last=ORDER_OK;q.route={};q.retry_ns=0;
    q.progress={};q.failed_access={};q.storage_wait_ns=0;q.storage_waiting=false;
    if(const auto *m=get<MoveOrder>(o,e,o->world->movement))q.route=m->route;
}
bool adopt(Orders *o,ecs::EcsEntity e,Queue &q){
    const auto *m=get<MoveOrder>(o,e,o->world->movement);
    CombatTask combat{};LogisticsTask log{};ecs::EcsEntity site{};
    if(combat_task(o->combat,e,&combat)&&(combat.owner == q.owner)&&combat.phase!=COMBAT_COMPLETE&&combat.phase!=COMBAT_PAUSED){
        q.active={ORDER_ATTACK,{},combat.target};q.running=true;
    }else if(logistics_task(o->logistics,e,&log)&&(log.owner == q.owner)&&(log.phase!=LOGISTICS_COMPLETE||log.release_pending)){
        q.active={log.kind==LOGISTICS_HAUL?ORDER_HAUL:ORDER_GATHER,log.deposit,log.storage,{log.resource,log.requested}};
        q.running=true;
    }else if(!construction_worker_site(o->construction,e,&site))return false;
    else if(site.generation){q.active={ORDER_CONSTRUCT,{},site};q.running=true;}
    else if(m&&m->route.generation){q.active={ORDER_MOVE};q.route=m->route;q.running=true;}
    return true;
}
bool invalidate_owner(Orders *o,ecs::EcsEntity e,ecs::EcsEntity owner){
    const auto *m=get<MoveOrder>(o,e,o->world->movement);
    if(m&&((m->route.generation&&(m->authorized_owner != owner))||
           (!m->route.generation&&m->state==MOVE_STALE))){
        if(actors_stop(o->actors,owner,&e,1)!=ACTORS_OK)return false;
    }
    CombatTask combat{};LogisticsTask log{};ecs::EcsEntity site{};
    if(combat_task(o->combat,e,&combat)&&(combat.owner != owner)&&
       combat_cancel(o->combat,owner,e,false)!=COMBAT_OK)return false;
    if(logistics_task(o->logistics,e,&log)&&(log.owner != owner)&&
       logistics_cancel(o->logistics,owner,e,false)!=LOGISTICS_OK)return false;
    if(!construction_worker_site(o->construction,e,&site))return false;
    ConstructionTask construction{};
    if(site.generation&&construction_task(o->construction,site,&construction)&&
       (construction.owner != owner)&&construction_cancel_worker(o->construction,owner,e,false)!=CONSTRUCTION_OK)return false;
    auto *q=queue(o,e);if(!q)return false;
    *q={};q->owner=owner;q->last=ORDER_INTERRUPTED;
    // A replacement installed by the new owner outside this dispatcher is
    // not stale. Adopt it rather than stopping it or starting pending work.
    return adopt(o,e,*q);
}
bool ensure(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e){
    if(auto *q=queue(o,e)){
        if((q->owner == owner))return true;
        return invalidate_owner(o,e,owner);
    }
    if(ecs::ecs_add(o->world->ecs,e,o->component,nullptr)!=ecs::ECS_OK)return false;
    auto *q=queue(o,e);if(!q)return false;q->owner=owner;return adopt(o,e,*q);
}
bool dispatch_gather(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &c,CombatVisible,void *,uint32_t *native,bool *,bool *){
    bool accepted=false;*native=logistics_assign(o->logistics,owner,e,c.source,c.target,&accepted);return accepted;
}
bool dispatch_haul(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &c,CombatVisible,void *,uint32_t *native,bool *,bool *){
    bool accepted=false;*native=logistics_haul(o->logistics,owner,e,c.source,c.target,c.amount,&accepted);return accepted;
}
bool dispatch_attack(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &c,CombatVisible visible,void *context,uint32_t *native,bool *,bool *){
    *native=combat_assign(o->combat,owner,e,c.target,visible,context);return *native==COMBAT_OK;
}
bool dispatch_construct(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &c,CombatVisible,void *,uint32_t *native,bool *,bool *){
    *native=construction_assign(o->construction,owner,e,c.target,true);return *native==CONSTRUCTION_OK;
}
bool dispatch_stop(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &,CombatVisible,void *,uint32_t *native,bool *,bool *){
    *native=actors_stop(o->actors,owner,&e,1);return *native==ACTORS_OK;
}
bool dispatch_storage(Orders *o,ecs::EcsEntity owner,ecs::EcsEntity e,const OrderCommand &c,CombatVisible,void *,
                      uint32_t *native,bool *waiting,bool *fatal){
    LogisticsAccess access{};
    if(!logistics_building_access(o->logistics,owner,c.target,&access)){*native=ACTORS_INVALID;return false;}
    *native=actors_move_access(o->actors,owner,e,access.x,access.z,access.range);
    *waiting=*native==ACTORS_OCCUPIED||*native==ACTORS_LIMIT;
    if(*native!=ACTORS_OK&&!*waiting)return false;
    // Accepted congestion is an explicit waiting order. Move to a real
    // staging slot outside the interaction circle when available; otherwise
    // stop without occupying another worker's destination on a fake path.
    if(*waiting&&actors_leave_access(o->actors,owner,e,access.x,access.z,access.range)!=ACTORS_OK&&
       actors_stop(o->actors,owner,&e,1)!=ACTORS_OK){*fatal=true;return false;}
    return true;
}
ActorStatus dispatch_move(Orders *o,ecs::EcsEntity owner,const ecs::EcsEntity *group,uint32_t count,const OrderCommand &c){
    return actors_move_formation(o->actors,owner,group,count,c.x,c.z);
}
bool dispatch_one(Orders *o,const OrderHandler &h,ecs::EcsEntity e,const OrderCommand &c,CombatVisible visible,void *context,
                  uint32_t *native,bool *fatal){
    auto *q=queue(o,e);if(!q||!h.dispatch)return false;
    const auto owner=q->owner;bool waiting=false;
    if(!h.dispatch(o,owner,e,c,visible,context,native,&waiting,fatal))return false;
    if(!cancel_other(o,owner,e,h.keep)){*fatal=true;return false;}
    q=queue(o,e);if(!q){*fatal=true;return false;}
    activate(o,e,*q,h,c,*native);
    if(waiting){q->storage_waiting=true;q->last=ORDER_WAITING;}
    return true;
}
bool dispatch_group(Orders *o,const OrderHandler &h,ecs::EcsEntity owner,const ecs::EcsEntity *group,uint32_t count,const OrderCommand &c,
                    uint32_t *native,bool *fatal){
    if(!h.group)return false;
    *native=h.group(o,owner,group,count,c);
    if(*native!=ACTORS_OK)return false;
    for(uint32_t i=0;i<count;++i){
        if(!cancel_other(o,owner,group[i],h.keep)){*fatal=true;return false;}
        auto *q=queue(o,group[i]);if(!q){*fatal=true;return false;}
        activate(o,group[i],*q,h,c,*native);
    }
    return true;
}
bool retry_move(uint32_t status){return status==ACTORS_LIMIT||status==ACTORS_OCCUPIED;}
bool retry_construct(uint32_t status){return status==CONSTRUCTION_BUSY||status==CONSTRUCTION_INSUFFICIENT||status==CONSTRUCTION_BLOCKED||status==CONSTRUCTION_LIMIT;}
bool retry_logistics(uint32_t status){return status==LOGISTICS_LIMIT;}
bool retry_attack(uint32_t status){return status==COMBAT_LIMIT;}
void wait(Orders *o,Queue &q,uint32_t native){
    q.last=ORDER_WAITING;q.native_status=native;q.retry_ns=o->blocked_retry_ns;
}
void pop(Orders *o,Queue &q){q.head=(q.head+1)%o->pending_capacity;--q.count;}
void terminal(Queue &q,OrderStatus last,uint32_t native){
    q.running=false;q.last=last;q.native_status=native;q.terminal_valid=true;q.terminal_kind=q.active.kind;
    q.terminal_status=last;q.terminal_native_status=native;
}
// Storage arrival is physical (within the current access circle); a blocked
// route must either make real progress, select another finite destination,
// or reach a terminal result so the FIFO cannot hang indefinitely.
bool observe_storage(Orders *o,ecs::EcsEntity e,Queue &q,uint64_t dt){
    LogisticsAccess access{};const auto *m=get<MoveOrder>(o,e,o->world->movement);
    auto finish=[&](OrderStatus status,ActorStatus native){
        if(m&&m->route==q.route&&actors_stop(o->actors,q.owner,&e,1)!=ACTORS_OK)return false;
        terminal(q,status,native);return true;
    };
    if(!building(o,q.owner,q.active.target)||!logistics_building_access(o->logistics,q.owner,q.active.target,&access))return finish(ORDER_REJECTED,ACTORS_INVALID);
    if(!m)return finish(ORDER_INTERRUPTED,ACTORS_INVALID);
    const bool arrived=m->state==MOVE_ARRIVED&&!m->route.generation;
    if(m->route!=q.route&&!arrived&&!(m->state==MOVE_STALE&&!m->route.generation))return finish(ORDER_INTERRUPTED,ACTORS_INVALID);
    if(q.storage_waiting){
        if(q.route.generation&&!arrived){
            if(m->state==MOVE_NO_PATH||m->state==MOVE_STALE||actors_route_stalled(o->actors,e,dt,o->blocked_retry_ns,&q.progress))
                return finish(ORDER_REJECTED,ACTORS_OCCUPIED);
            return true;
        }
        if(q.route.generation){
            if(actors_stop(o->actors,q.owner,&e,1)!=ACTORS_OK)return false;
            q.route={};q.progress={};q.storage_wait_ns=0;
        }
        if(mobility_immobile(*o->world,e))return true;
        q.storage_wait_ns=dt>UINT64_MAX-q.storage_wait_ns?UINT64_MAX:q.storage_wait_ns+dt;
        if(q.storage_wait_ns<o->blocked_retry_ns)return true;
        // Retry against a fresh snapshot once after staging/no progress.
        // A still-occupied or route-limited approach is a visible rejection,
        // not an indefinitely blocked active order.
        const auto result=actors_move_access(o->actors,q.owner,e,access.x,access.z,access.range);
        if(result!=ACTORS_OK)return finish(ORDER_REJECTED,result);
        q.route=get<MoveOrder>(o,e,o->world->movement)->route;q.progress={};q.storage_waiting=false;q.last=ORDER_OK;q.native_status=ACTORS_OK;
        return true;
    }
    if(arrived){
        const auto *p=get<scene::Transform>(o,e,o->world->scene.local);
        if(p&&hypot(double(p->translation.x)-access.x,double(p->translation.z)-access.z)<=access.range){terminal(q,ORDER_COMPLETED,ACTORS_OK);return true;}
        return finish(ORDER_REJECTED,ACTORS_NO_PATH);
    }
    if(m->state==MOVE_STALE||m->state==MOVE_NO_PATH||actors_route_stalled(o->actors,e,dt,o->blocked_retry_ns,&q.progress)){
        const auto result=actors_retry_access(o->actors,q.owner,e,access.x,access.z,access.range,&q.failed_access);
        if(result!=ACTORS_OK)return finish(ORDER_REJECTED,result);
        q.route=get<MoveOrder>(o,e,o->world->movement)->route;q.progress={};q.last=ORDER_OK;q.native_status=ACTORS_OK;
    }
    return true;
}
bool observe_move(Orders *o,ecs::EcsEntity e,Queue &q,uint64_t){
    const auto *m=get<MoveOrder>(o,e,o->world->movement);
    if(m&&m->state==MOVE_ARRIVED&&!m->route.generation)terminal(q,ORDER_COMPLETED,ACTORS_OK);
    else if(m&&((m->state==MOVE_STALE&&!m->route.generation)||(m->state==MOVE_NO_PATH&&(m->route==q.route)))){
        if(actors_stop(o->actors,q.owner,&e,1)!=ACTORS_OK)return false;
        terminal(q,ORDER_REJECTED,ACTORS_NO_PATH);
    }else if(!m||m->route!=q.route)terminal(q,ORDER_INTERRUPTED,ACTORS_INVALID);
    return true;
}
bool observe_logistics(Orders *o,ecs::EcsEntity e,Queue &q,LogisticsKind kind){
    const auto &c=q.active;LogisticsTask t{};
    if(!logistics_task(o->logistics,e,&t)||(t.deposit != c.source)||(t.storage != c.target)||
       t.kind!=kind||(kind==LOGISTICS_HAUL&&(t.resource!=c.amount.resource||t.requested!=c.amount.quantity)))
        terminal(q,ORDER_INTERRUPTED,LOGISTICS_INTERRUPTED);
    else if(t.phase==LOGISTICS_COMPLETE&&!t.release_pending)terminal(q,ORDER_COMPLETED,LOGISTICS_OK);
    else if(t.phase==LOGISTICS_PAUSED){
        q.native_status=t.status;
        if(t.status==LOGISTICS_STALE||t.status==LOGISTICS_OWNER||t.status==LOGISTICS_INVALID||t.status==LOGISTICS_INTERRUPTED)
            terminal(q,ORDER_REJECTED,t.status);
    }
    return true;
}
bool observe_gather(Orders *o,ecs::EcsEntity e,Queue &q,uint64_t){return observe_logistics(o,e,q,LOGISTICS_GATHER);}
bool observe_haul(Orders *o,ecs::EcsEntity e,Queue &q,uint64_t){return observe_logistics(o,e,q,LOGISTICS_HAUL);}
bool observe_attack(Orders *o,ecs::EcsEntity e,Queue &q,uint64_t){
    CombatTask t{};
    if(!combat_task(o->combat,e,&t)||(t.target != q.active.target))terminal(q,ORDER_INTERRUPTED,COMBAT_INTERRUPTED);
    else if(t.phase==COMBAT_COMPLETE)terminal(q,ORDER_COMPLETED,t.status);
    else if(t.phase==COMBAT_PAUSED)terminal(q,ORDER_REJECTED,t.status);
    else q.native_status=t.status;
    return true;
}
bool observe_construct(Orders *o,ecs::EcsEntity e,Queue &q,uint64_t){
    ConstructionTask t{};
    if(!construction_task(o->construction,q.active.target,&t))terminal(q,ORDER_REJECTED,CONSTRUCTION_INVALID);
    else if(t.phase==CONSTRUCTION_COMPLETE)terminal(q,ORDER_COMPLETED,t.status);
    else if((t.worker != e))terminal(q,t.phase==CONSTRUCTION_PAUSED?ORDER_REJECTED:ORDER_INTERRUPTED,t.status);
    return true;
}
// Ordered only for the temporary OrderKind adapter. Keys are the stable
// identity; no wire ordinals are inferred from this local table.
constexpr OrderHandler handlers[]{
    {ORDER_MOVE,"order.move",authorize_move,nullptr,dispatch_move,observe_move,retry_move,TASK_NONE,true,true},
    {ORDER_STORAGE_MOVE,"order.storage_move",authorize_storage,dispatch_storage,nullptr,observe_storage,retry_move,TASK_NONE,true,true},
    {ORDER_GATHER,"order.gather",authorize_gather,dispatch_gather,nullptr,observe_gather,retry_logistics,TASK_LOGISTICS,true,true},
    {ORDER_HAUL,"order.haul",authorize_haul,dispatch_haul,nullptr,observe_haul,retry_logistics,TASK_LOGISTICS,true,true},
    {ORDER_ATTACK,"order.attack",authorize_attack,dispatch_attack,nullptr,observe_attack,retry_attack,TASK_COMBAT,true,true},
    {ORDER_CONSTRUCT,"order.construct",authorize_construct,dispatch_construct,nullptr,observe_construct,retry_construct,TASK_CONSTRUCTION,true,true},
    {ORDER_STOP,"order.stop",authorize_stop,dispatch_stop,nullptr,nullptr,nullptr,TASK_NONE,false,false}};
constexpr bool registered_handlers_valid(){
    if(sizeof(handlers)/sizeof(*handlers)!=ORDER_STOP+1)return false;
    for(uint32_t i=0;i<sizeof(handlers)/sizeof(*handlers);++i){
        const auto &h=handlers[i];
        if(h.kind!=OrderKind(i)||!h.key||!*h.key||!h.authorize||bool(h.dispatch)==bool(h.group)||
           h.running!=bool(h.observe)||h.append!=bool(h.retryable))return false;
        for(uint32_t j=0;j<i;++j){
            const char *a=h.key,*b=handlers[j].key;
            while(*a&&*a==*b){++a;++b;}
            if(*a==*b)return false;
        }
    }
    return true;
}
static_assert(registered_handlers_valid());
const OrderHandler *handler(OrderKind kind){return uint32_t(kind)<sizeof(handlers)/sizeof(*handlers)?handlers+uint32_t(kind):nullptr;}
bool observe(Orders *o,ecs::EcsEntity e,Queue &q,uint64_t dt){
    if(!q.running)return true;
    const auto *h=handler(q.active.kind);return h&&h->observe&&h->observe(o,e,q,dt);
}
bool less(Ready a,Ready b){
    if(a.ticket!=b.ticket)return a.ticket<b.ticket;
    return a.priority<b.priority;
}

}
const char *order_key(OrderKind kind){const auto *h=handler(kind);return h?h->key:nullptr;}
bool order_kind(const char *key,OrderKind *out){
    if(!key||!out)return false;
    for(uint32_t i=0;i<sizeof(handlers)/sizeof(*handlers);++i)if(!strcmp(handlers[i].key,key)){*out=handlers[i].kind;return true;}
    return false;
}
bool orders_can_issue(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity actor,const OrderCommand &command,CombatVisible visible,void *context){
    const auto *h=handler(command.kind);return o&&h&&valid(o,*h,owner,actor,command,visible,context);
}
Orders *orders_create(World *w,Actors *actors,Logistics *log,Construction *construct,Combat *combat,
                      uint32_t ac,uint32_t pc,size_t budget,uint64_t retry_ns){
    if(!w||!w->ecs||!actors||!log||!construct||!combat||!ac||ac>w->max_entities||!pc||!retry_ns||
       size_t(pc)>(SIZE_MAX-sizeof(Queue))/sizeof(Pending))return nullptr;
    const size_t stride=sizeof(Queue)+size_t(pc)*sizeof(Pending);
    // Preflight requested queue rows + command scratch, then measure the
    // exact ECS reserve delta (including sparse pages and pointer directory).
    // Setup failure means caller must discard the partially registered world.
    if(stride>SIZE_MAX-sizeof(Ready)-2*sizeof(ecs::EcsEntity))return nullptr;
    const size_t per_actor=stride+sizeof(Ready)+2*sizeof(ecs::EcsEntity);
    if(budget<sizeof(Orders)||size_t(w->max_entities)>(budget-sizeof(Orders))/sizeof(uint32_t)||
       size_t(ac)>(budget-sizeof(Orders)-size_t(w->max_entities)*sizeof(uint32_t))/per_actor)return nullptr;
    const size_t own_bytes=sizeof(Orders)+size_t(w->max_entities)*sizeof(uint32_t)+
                           size_t(ac)*(sizeof(Ready)+sizeof(ecs::EcsEntity));
    const auto before=ecs::ecs_stats(w->ecs).allocated_bytes;
    auto *o=static_cast<Orders *>(calloc(1,sizeof(Orders)));if(!o)return nullptr;
    o->world=w;o->actors=actors;o->logistics=log;o->construction=construct;o->combat=combat;
    o->actors_capacity=ac;o->pending_capacity=pc;o->stride=stride;o->blocked_retry_ns=retry_ns;
    o->ready=static_cast<Ready *>(calloc(ac,sizeof(Ready)));
    o->group=static_cast<ecs::EcsEntity *>(calloc(ac,sizeof(ecs::EcsEntity)));
    o->seen=static_cast<uint32_t *>(calloc(w->max_entities,sizeof(uint32_t)));
    if(!o->ready||!o->group||!o->seen||
       ecs::ecs_register(w->ecs,{stride,alignof(Queue),ecs::ECS_SPARSE},&o->component)!=ecs::ECS_OK||
       ecs::ecs_reserve_sparse(w->ecs,o->component,ac)!=ecs::ECS_OK||
       ecs::ecs_reserve_sparse_range(w->ecs,o->component,0,w->max_entities)!=ecs::ECS_OK){orders_destroy(o);return nullptr;}
    const auto after=ecs::ecs_stats(w->ecs).allocated_bytes;
    if(after<before||after-before>budget-own_bytes){orders_destroy(o);return nullptr;}
    return o;
}
void orders_destroy(Orders *o){if(o){free(o->ready);free(o->group);free(o->seen);free(o);}}
OrderResult orders_issue(Orders *o,ecs::EcsEntity owner,const ecs::EcsEntity *units,uint32_t count,
                         OrderCommand command,bool append,CombatVisible visible,void *context){
    const auto *h=handler(command.kind);
    if(!h||!o||!units||!count||count>o->actors_capacity||!get<Player>(o,owner,o->world->player)||o->ticket==UINT64_MAX)
        return {ORDER_INVALID};
    if(++o->stamp==0){for(uint32_t i=0;i<o->world->max_entities;++i)o->seen[i]=0;o->stamp=1;}
    for(uint32_t i=0;i<count;++i){
        const auto e=units[i];
        if(e.index>=o->world->max_entities||o->seen[e.index]==o->stamp||!owned(o,owner,e))
            return {ORDER_OWNER,0,count};
        o->seen[e.index]=o->stamp;
    }
    append=append&&h->append;
    // Reject malformed group/queued commands before creating or adopting
    // queue rows. Preserve partial acceptance of existing direct singles.
    if(append||h->group)for(uint32_t i=0;i<count;++i){
        if(!valid(o,*h,owner,units[i],command,visible,context))return {ORDER_REJECTED,0,count};
        const auto *q=queue(o,units[i]);
        if(append&&q&&q->owner==owner&&q->count>=o->pending_capacity)return {ORDER_LIMIT,0,count};
    }
    for(uint32_t i=0;i<count;++i)if(!ensure(o,owner,units[i]))return {ORDER_LIMIT,0,count};
    if(append){
        for(uint32_t i=0;i<count;++i){
            const auto *q=queue(o,units[i]);
            if(q->count>=o->pending_capacity)return {ORDER_LIMIT,0,count};
        }
        const uint64_t ticket=++o->ticket;
        for(uint32_t i=0;i<count;++i){
            auto *q=queue(o,units[i]);
            if(!q->running&&!q->count){q->last=ORDER_OK;q->native_status=0;q->retry_ns=0;}
            entries(q)[(uint64_t(q->head)+q->count)%o->pending_capacity]={command,ticket};++q->count;
        }
        return {ORDER_OK,count,0};
    }
    if(!actors_access_begin(o->actors))return {ORDER_INTERNAL,0,count};
    bool fatal=false;uint32_t accepted=0,native=0;
    if(h->group){
        if(dispatch_group(o,*h,owner,units,count,command,&native,&fatal)){
            for(uint32_t i=0;i<count;++i){auto *q=queue(o,units[i]);q->head=q->count=0;}
            accepted=count;
        }
    }else for(uint32_t i=0;i<count;++i){
        if(valid(o,*h,owner,units[i],command,visible,context)&&dispatch_one(o,*h,units[i],command,visible,context,&native,&fatal)){
            auto *q=queue(o,units[i]);q->head=q->count=0;++accepted;
        }
        if(fatal)break;
    }
    actors_access_end(o->actors);
    return {fatal?ORDER_INTERNAL:accepted?ORDER_OK:ORDER_REJECTED,accepted,count-accepted,native};
}
OrderResult orders_issue_key(Orders *o,ecs::EcsEntity owner,const ecs::EcsEntity *units,uint32_t count,
                             const char *key,OrderCommand command,bool append,CombatVisible visible,void *context){
    if(!order_kind(key,&command.kind))return {ORDER_INVALID};
    return orders_issue(o,owner,units,count,command,append,visible,context);
}
static bool tick_orders(Orders *o,uint64_t dt,CombatVisible visible,void *context){
    ecs::EcsQuery query{};
    if(ecs::ecs_query_begin(o->world->ecs,{&o->component,1},{},&query)!=ecs::ECS_OK)return false;
    ecs::EcsBatch batch{};ecs::EcsStatus status{};uint32_t count=0,transfers=0;
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t stride{};auto *base=static_cast<uint8_t *>(ecs::ecs_batch_column(&batch,o->component,&stride));
        if(!base||stride!=o->stride)return false;
        for(uint32_t i=0;i<batch.count;++i){
            auto &q=*reinterpret_cast<Queue *>(base+size_t(i)*stride);const auto e=batch.entities[i];
            if(!owned(o,q.owner,e)){
                q.running=false;q.count=q.head=0;q.last=ORDER_INTERRUPTED;q.retry_ns=0;
                const auto *a=get<Owner>(o,e,o->world->owner);
                if(a&&world_alive(*o->world,e)&&(a->owner != q.owner)&&owned(o,a->owner,e)){
                    if(transfers>=o->actors_capacity)return false;
                    o->group[transfers++]=e;
                }
                continue;
            }
            if(!observe(o,e,q,dt))return false;
            if(!q.running&&q.last==ORDER_INTERRUPTED){q.count=q.head=0;}
            if(q.retry_ns){q.retry_ns=dt>=q.retry_ns?0:q.retry_ns-dt;}
            if(!q.running&&q.count&&!q.retry_ns){
                if(count>=o->actors_capacity)return false;
                const auto priority=world_arbitration_key(*o->world,e);if(!priority)return false;
                o->ready[count++]={e,entries(&q)[q.head].ticket,priority};
            }
        }
    }
    if(status!=ecs::ECS_END)return false;
    // ECS structural task removal only after the queue query is complete.
    for(uint32_t i=0;i<transfers;++i){
        const auto e=o->group[i];auto *q=queue(o,e);const auto *a=get<Owner>(o,e,o->world->owner);
        if(!a||!q||!invalidate_owner(o,e,a->owner))return false;
    }
    algorithm::heap_sort(o->ready,count,less);
    for(uint32_t i=0;i<count;){
        uint32_t end=i+1;while(end<count&&o->ready[end].ticket==o->ready[i].ticket)++end;
        const auto *initial=queue(o,o->ready[i].entity);if(!initial||!initial->count)return false;
        const auto command=entries(const_cast<Queue *>(initial))[initial->head].command;const auto owner=initial->owner;
        const auto *h=handler(command.kind);if(!h||!h->append||!h->retryable)return false;
        uint32_t groups=0,native=0;bool fatal=false;
        for(uint32_t j=i;j<end;++j){
            const auto e=o->ready[j].entity;auto *q=queue(o,e);
            if(!q||!q->count||(q->owner != owner))return false;
            // Gather visibility is authorized at acceptance. A previously observed
            // source can be approached/harvested after losing sight; still revalidate
            // live resource stock, ownership and target generation. Attack requires
            // current visibility both here and during combat.
            if(!valid(o,*h,owner,e,command,visible,context,false)){pop(o,*q);q->active=command;terminal(*q,ORDER_REJECTED,0);continue;}
            if(h->group)o->group[groups++]=e;
            else{
                const bool accepted=dispatch_one(o,*h,e,command,visible,context,&native,&fatal);
                q=queue(o,e);if(!q)return false;
                if(accepted)pop(o,*q);
                else if(h->retryable(native))wait(o,*q,native);
                else{pop(o,*q);q->active=command;terminal(*q,ORDER_REJECTED,native);}
            }
            if(fatal)return false;
        }
        if(groups){
            const bool accepted=dispatch_group(o,*h,owner,o->group,groups,command,&native,&fatal);
            if(fatal)return false;
            for(uint32_t j=0;j<groups;++j){
                auto &q=*queue(o,o->group[j]);
                if(accepted)pop(o,q);
                else if(h->retryable(native))wait(o,q,native);
                else{pop(o,q);q.active=command;terminal(q,ORDER_REJECTED,native);}
            }
        }
        if(fatal)return false;
        i=end;
    }
    return true;
}
bool orders_tick(Orders *o,uint64_t dt,CombatVisible visible,void *context){
    if(!o||!dt||!actors_access_begin(o->actors))return false;
    const bool ok=tick_orders(o,dt,visible,context);actors_access_end(o->actors);return ok;
}
bool orders_retire_dead_actor(Orders *o,ecs::EcsEntity e){
    if(!o||!ecs::ecs_alive(o->world->ecs,e)||world_alive(*o->world,e))return false;
    return !ecs::ecs_has(o->world->ecs,e,o->component)||ecs::ecs_remove(o->world->ecs,e,o->component)==ecs::ECS_OK;
}
bool orders_view(const Orders *o,ecs::EcsEntity e,OrderView *out){
    if(!o||!out)return false;
    const auto *q=queue(o,e);if(!q)return false;
    *out={q->running,q->active.kind,q->count,q->last,q->native_status,q->terminal_valid,q->terminal_kind,q->terminal_status,q->terminal_native_status};return true;
}
bool orders_active_command(const Orders *o,ecs::EcsEntity actor,OrderCommand *out){
    if(!o||!out)return false;
    const auto *q=queue(o,actor);if(!q||!q->running)return false;
    *out=q->active;return true;
}
namespace {
using schema::Property;using schema::PropertyType;
#define CHECKPOINT_FIELD(n,t) {#n,#n,PropertyType::t,offsetof(OrderCheckpointRow,n),0}
#define CHECKPOINT_TEXT(n) {#n,#n,PropertyType::text,offsetof(OrderCheckpointRow,n),sizeof(OrderCheckpointRow::n)}
#define CHECKPOINT_SLOT(n) {"failed_slot_" #n,"Failed slot",PropertyType::u32,offsetof(OrderCheckpointRow,failed_slots)+sizeof(uint32_t)*n,0}
constexpr Property checkpoint_fields[]{
    CHECKPOINT_FIELD(actor,u64),CHECKPOINT_FIELD(owner,u64),CHECKPOINT_FIELD(source,u64),CHECKPOINT_FIELD(target,u64),CHECKPOINT_FIELD(quantity,u64),
    CHECKPOINT_FIELD(ticket,u64),CHECKPOINT_FIELD(retry_ns,u64),CHECKPOINT_FIELD(storage_wait_ns,u64),CHECKPOINT_FIELD(stalled_ns,u64),CHECKPOINT_FIELD(best_rank,u64),
    CHECKPOINT_FIELD(sequence,u32),CHECKPOINT_FIELD(native_status,u32),CHECKPOINT_FIELD(last,u32),CHECKPOINT_FIELD(terminal_status,u32),CHECKPOINT_FIELD(terminal_native_status,u32),
    CHECKPOINT_FIELD(best_detour_goal,u32),CHECKPOINT_FIELD(best_detour_steps,u32),CHECKPOINT_FIELD(best_waypoint_goal,u32),CHECKPOINT_FIELD(failed_count,u32),
    CHECKPOINT_SLOT(0),CHECKPOINT_SLOT(1),CHECKPOINT_SLOT(2),CHECKPOINT_SLOT(3),CHECKPOINT_SLOT(4),CHECKPOINT_SLOT(5),CHECKPOINT_SLOT(6),CHECKPOINT_SLOT(7),
    CHECKPOINT_SLOT(8),CHECKPOINT_SLOT(9),CHECKPOINT_SLOT(10),CHECKPOINT_SLOT(11),CHECKPOINT_SLOT(12),CHECKPOINT_SLOT(13),CHECKPOINT_SLOT(14),CHECKPOINT_SLOT(15),
    CHECKPOINT_FIELD(best_distance,f64),CHECKPOINT_FIELD(best_detour_distance,f64),CHECKPOINT_FIELD(best_waypoint_distance,f64),CHECKPOINT_FIELD(best_target_distance,f64),
    CHECKPOINT_FIELD(x,f32),CHECKPOINT_FIELD(z,f32),CHECKPOINT_TEXT(key),CHECKPOINT_TEXT(resource),CHECKPOINT_TEXT(terminal_key),
    CHECKPOINT_FIELD(running,boolean),CHECKPOINT_FIELD(storage_waiting,boolean),CHECKPOINT_FIELD(terminal_valid,boolean),CHECKPOINT_FIELD(route_matches,boolean),
    CHECKPOINT_FIELD(progress_current,boolean),CHECKPOINT_FIELD(failed_current,boolean),CHECKPOINT_FIELD(target_observed,boolean)};
#undef CHECKPOINT_FIELD
#undef CHECKPOINT_TEXT
#undef CHECKPOINT_SLOT
static_assert(access_failed_slot_limit==16);
bool checkpoint_valid(const void *p){
    const auto &r=*static_cast<const OrderCheckpointRow *>(p);OrderKind k{};
    if(!r.actor||!r.owner||!order_kind(r.key,&k)||r.last>ORDER_WAITING||r.terminal_status>ORDER_WAITING||
       !route_monitor_checkpoint_valid(r))return false;
    if(r.sequence)return r.ticket&&handler(k)->append&&!r.running&&!r.terminal_valid&&!r.retry_ns&&!r.storage_wait_ns&&!r.storage_waiting&&
        !r.route_matches&&!r.progress_current&&!r.failed_current&&!r.last&&!r.native_status&&!r.terminal_status&&!r.terminal_native_status&&!r.terminal_key[0];
    if(r.ticket||(r.running&&!handler(k)->running)||(r.storage_waiting&&(!r.running||k!=ORDER_STORAGE_MOVE))||
       (r.terminal_valid&&!order_kind(r.terminal_key,&k)))return false;
    return true;
}
bool checkpoint_less(const OrderCheckpointRow &a,const OrderCheckpointRow &b){return a.actor!=b.actor?a.actor<b.actor:a.sequence<b.sequence;}
template<size_t N> bool copy_key(char (&out)[N],const char *key){
    if(!key||strlen(key)>=N)return false;
    strcpy(out,key);return true;
}
bool encode_command(const World &w,const OrderCommand &c,OrderCheckpointRow &r){
    if(!copy_key(r.key,order_key(c.kind)))return false;
    // Already-despawned targets are intentionally unresolved: the same
    // authoritative handler rejects an absent target, never a reused handle.
    if(c.source.generation){r.source=world_identity(w,c.source);if(!r.source&&ecs::ecs_alive(w.ecs,c.source))return false;}
    if(c.target.generation){r.target=world_identity(w,c.target);if(!r.target&&ecs::ecs_alive(w.ecs,c.target))return false;}
    if(c.kind==ORDER_HAUL){
        if(c.amount.resource>=w.content->resource_count||!copy_key(r.resource,w.content->resources[c.amount.resource]->id))return false;
        r.quantity=c.amount.quantity;
    }
    r.x=c.x;r.z=c.z;return true;
}
bool decode_command(const World &w,const OrderCheckpointRow &r,OrderCommand *out){
    OrderCommand c{};
    if(!order_kind(r.key,&c.kind))return false;
    if(r.source){c.source=world_resolve_identity(w,r.source);if(!c.source.generation)return false;}
    if(r.target){c.target=world_resolve_identity(w,r.target);if(!c.target.generation)return false;}
    if(c.kind==ORDER_HAUL){if(!r.quantity||!content_find_resource(*w.content,r.resource,&c.amount.resource))return false;c.amount.quantity=r.quantity;}
    else if(r.resource[0]||r.quantity)return false;
    c.x=r.x;c.z=r.z;*out=c;return true;
}
bool movement_channel(OrderKind k){return k==ORDER_MOVE||k==ORDER_STORAGE_MOVE;}
bool checkpoint_active_supported(const Orders *o,ecs::EcsEntity actor,ecs::EcsEntity owner,const OrderCommand &c){
    if(movement_channel(c.kind))return true;
    if(c.kind==ORDER_ATTACK){CombatTask t{};return combat_task(o->combat,actor,&t)&&t.owner==owner&&t.target==c.target;}
    if(c.kind==ORDER_CONSTRUCT){ConstructionTask t{};return construction_task(o->construction,c.target,&t)&&t.owner==owner&&t.worker==actor&&
        (t.phase==CONSTRUCTION_TO_SITE||t.phase==CONSTRUCTION_WORKING);}
    if(c.kind!=ORDER_GATHER&&c.kind!=ORDER_HAUL)return false;
    LogisticsTask t{};
    return logistics_task(o->logistics,actor,&t)&&t.owner==owner&&t.deposit==c.source&&t.storage==c.target&&
        (c.kind==ORDER_GATHER?t.kind==LOGISTICS_GATHER:t.kind==LOGISTICS_HAUL&&t.resource==c.amount.resource&&t.requested==c.amount.quantity);
}
struct CheckpointNative {ecs::EcsEntity actor,owner;OrderCommand command;uint64_t ticket;uint32_t index;};
bool ticket_less(const CheckpointNative &a,const CheckpointNative &b){return a.ticket<b.ticket;}
bool same_command(const OrderCommand &a,const OrderCommand &b){
    return a.kind==b.kind&&a.source==b.source&&a.target==b.target&&a.amount.resource==b.amount.resource&&a.amount.quantity==b.amount.quantity&&a.x==b.x&&a.z==b.z;
}
}
const schema::Schema order_checkpoint_schema{"veinbash.save.orders","Order checkpoint",checkpoint_fields,nullptr,
    {sizeof(OrderCheckpointRow),alignof(OrderCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(checkpoint_fields)/sizeof(*checkpoint_fields)),false,checkpoint_valid,1};
bool order_checkpoint_size(const Orders *o,uint32_t *count){
    if(!o||!count)return false;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus status{};uint32_t n=0;
    if(ecs::ecs_query_begin(o->world->ecs,{&o->component,1},{},&q)!=ecs::ECS_OK)return false;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *base=static_cast<const uint8_t *>(ecs::ecs_batch_column_const(&b,o->component,&stride));
        if(!base||stride!=o->stride)return false;
        for(uint32_t i=0;i<b.count;++i){
            const auto &v=*reinterpret_cast<const Queue *>(base+size_t(i)*stride);
            if(v.count>=UINT32_MAX-n||v.count>o->pending_capacity)return false;
            n+=v.count+1;
        }
    }
    if(status!=ecs::ECS_END)return false;
    *count=n;return true;
}
bool order_checkpoint_collect(const Orders *o,OrderCheckpointRow *rows,uint32_t capacity,uint32_t *count,uint64_t *ticket){
    if(count)*count=0;
    if(!o||!count||!ticket||(capacity&&!rows)||!world_identity_enabled(*o->world))return false;
    const auto &w=*o->world;ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(w.ecs,{&o->component,1},{},&query)!=ecs::ECS_OK)return false;
    uint32_t total=0;ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t stride{};const auto *base=static_cast<const uint8_t *>(ecs::ecs_batch_column_const(&batch,o->component,&stride));
        if(!base||stride!=o->stride)return false;
        for(uint32_t i=0;i<batch.count;++i){
            const auto &q=*reinterpret_cast<const Queue *>(base+size_t(i)*stride);const auto actor=batch.entities[i];
            if(q.count>=capacity-total||q.count>o->pending_capacity||!owned(o,q.owner,actor)||(q.running&&!checkpoint_active_supported(o,actor,q.owner,q.active)))return false;
            const auto *move=get<MoveOrder>(o,actor,w.movement);if(!move)return false;
            auto &r=rows[total++];r={};r.actor=world_identity(w,actor);r.owner=world_identity(w,q.owner);
            if(!encode_command(w,q.active,r))return false;
            r.running=q.running;r.last=q.last;r.native_status=q.native_status;r.retry_ns=q.retry_ns;r.storage_wait_ns=q.storage_wait_ns;
            r.storage_waiting=q.storage_waiting;r.route_matches=movement_channel(q.active.kind)&&q.route==move->route;
            if(q.running&&movement_channel(q.active.kind)&&!r.route_matches&&move->route.generation)return false;
            r.terminal_valid=q.terminal_valid;r.terminal_status=q.terminal_status;r.terminal_native_status=q.terminal_native_status;
            if(q.terminal_valid&&!copy_key(r.terminal_key,order_key(q.terminal_kind)))return false;
            if(movement_channel(q.active.kind)&&!route_monitor_checkpoint_capture(r,*move,map_revision(w.map),q.progress,q.failed_access))return false;
            if(!schema::schema_value_valid(order_checkpoint_schema,&r))return false;
            for(uint32_t j=0;j<q.count;++j){
                const auto &p=entries(const_cast<Queue *>(&q))[(uint64_t(q.head)+j)%o->pending_capacity];
                auto &pending=rows[total++];pending={};pending.actor=r.actor;pending.owner=r.owner;pending.sequence=j+1;pending.ticket=p.ticket;
                if(!encode_command(w,p.command,pending)||!schema::schema_value_valid(order_checkpoint_schema,&pending))return false;
            }
        }
    }
    if(status!=ecs::ECS_END)return false;
    if(total)algorithm::heap_sort(rows,total,checkpoint_less);
    *count=total;*ticket=o->ticket;return true;
}
bool order_checkpoint_restore(Orders *o,const OrderCheckpointRow *rows,uint32_t count,uint64_t ticket,size_t budget){
    if(!o||(count&&!rows)||o->ticket||!world_identity_enabled(*o->world)||count>budget/sizeof(CheckpointNative)/2)return false;
    auto &w=*o->world;ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(w.ecs,{&o->component,1},{},&query)!=ecs::ECS_OK||ecs::ecs_query_next(&query,&batch)!=ecs::ECS_END)return false;
    auto *native=count?static_cast<CheckpointNative *>(calloc(size_t(count)*2,sizeof(CheckpointNative))):nullptr;
    if(count&&!native)return false;
    auto *tickets=native?native+count:nullptr;uint32_t ticket_count=0,headers=0;bool ok=true;
    const uint32_t cells=map_cell_count(w.map);const uint64_t revision=map_revision(w.map);
    for(uint32_t i=0;i<count&&ok;++i){
        const auto &r=rows[i];auto &n=native[i];
        if(!schema::schema_value_valid(order_checkpoint_schema,&r)||(i&&!checkpoint_less(rows[i-1],r))||
           !decode_command(w,r,&n.command)){ok=false;break;}
        if(r.sequence&&n.command.kind==ORDER_MOVE){uint32_t cell{};if(!map_world_to_cell(w.map,n.command.x,n.command.z,&cell)){ok=false;break;}}
        n.actor=world_resolve_identity(w,r.actor);n.owner=world_resolve_identity(w,r.owner);n.ticket=r.ticket;n.index=i;
        if(!owned(o,n.owner,n.actor)){ok=false;break;}
        if(r.sequence){
            if(!i||rows[i-1].actor!=r.actor||rows[i-1].owner!=r.owner||rows[i-1].sequence+1!=r.sequence||
               r.sequence>o->pending_capacity||r.ticket>ticket||rows[i-1].ticket>=r.ticket){ok=false;break;}
            tickets[ticket_count++]=n;continue;
        }
        if(++headers>o->actors_capacity||r.retry_ns>o->blocked_retry_ns||(r.running&&!checkpoint_active_supported(o,n.actor,n.owner,n.command))||
           !route_monitor_checkpoint_cells(r,cells)){ok=false;break;}
        const auto *m=get<MoveOrder>(o,n.actor,w.movement);
        if(!m||(r.running&&movement_channel(n.command.kind)&&m->route.generation&&!r.route_matches)||(r.progress_current&&!r.route_matches)||
           (!movement_channel(n.command.kind)&&(r.route_matches||r.progress_current||r.failed_current))){ok=false;break;}
    }
    if(ok&&ticket_count){
        algorithm::heap_sort(tickets,ticket_count,ticket_less);
        for(uint32_t i=1;i<ticket_count;++i)if(tickets[i-1].ticket==tickets[i].ticket&&
           (tickets[i-1].owner!=tickets[i].owner||!same_command(tickets[i-1].command,tickets[i].command)))ok=false;
    }
    for(uint32_t i=0;i<count&&ok;++i){
        const auto &r=rows[i];const auto &n=native[i];
        if(!r.sequence){
            if(ecs::ecs_add(w.ecs,n.actor,o->component,nullptr)!=ecs::ECS_OK){ok=false;break;}
            auto *q=queue(o,n.actor);if(!q){ok=false;break;}
            *q={};q->owner=n.owner;q->active=n.command;q->running=r.running;q->last=OrderStatus(r.last);q->native_status=r.native_status;
            q->retry_ns=r.retry_ns;q->storage_wait_ns=r.storage_wait_ns;q->storage_waiting=r.storage_waiting;
            q->terminal_valid=r.terminal_valid;q->terminal_status=OrderStatus(r.terminal_status);q->terminal_native_status=r.terminal_native_status;
            if(r.terminal_valid&&!order_kind(r.terminal_key,&q->terminal_kind)){ok=false;break;}
            const auto *m=get<MoveOrder>(o,n.actor,w.movement);
            if(r.route_matches)q->route=m->route;
            // Preserve the saved detached relationship even for a terminal
            // movement row. An empty handle would compare equal to the empty
            // restored route and change route_matches on the next save.
            else if(movement_channel(n.command.kind))q->route={UINT32_MAX,1};
            route_monitor_checkpoint_restore(r,*m,revision,&q->progress,&q->failed_access);
        }else{
            auto *q=queue(o,n.actor);if(!q){ok=false;break;}
            entries(q)[q->count++]={n.command,r.ticket};
        }
    }
    if(ok)o->ticket=ticket;
    free(native);return ok;
}
bool orders_active_logistics(const Orders *o,ecs::EcsEntity actor,ecs::EcsEntity owner){
    const auto *q=o?queue(o,actor):nullptr;
    return q&&q->running&&q->owner==owner&&(q->active.kind==ORDER_GATHER||q->active.kind==ORDER_HAUL)&&
           checkpoint_active_supported(o,actor,owner,q->active);
}
bool orders_active_construction(const Orders *o,ecs::EcsEntity actor,ecs::EcsEntity owner){
    const auto *q=o?queue(o,actor):nullptr;
    return q&&q->running&&q->owner==owner&&q->active.kind==ORDER_CONSTRUCT&&checkpoint_active_supported(o,actor,owner,q->active);
}
bool order_checkpoint_claim(const Orders *o,CheckpointComponents m){return o&&checkpoint_claim(m,o->component);}
}
