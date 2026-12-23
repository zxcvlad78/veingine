#include "simulation/orders.hpp"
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
struct Ready { ecs::EcsEntity entity; uint64_t ticket; };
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
bool authorize_gather(const Orders *o,ecs::EcsEntity owner,ecs::EcsEntity,const OrderCommand &c,CombatVisible visible,void *context,bool accepting){
    uint64_t left{};return (!accepting||!visible||visible(context,owner,c.source))&&building(o,owner,c.target)&&
        inventory_deposit_remaining(logistics_inventory(o->logistics),c.source,&left)&&left>0;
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
           d->period_ns&&d->impact_ns&&d->impact_ns<=d->period_ns&&isfinite(d->damage)&&d->damage>0&&isfinite(d->reach)&&d->reach>0&&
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
    return a.entity.index<b.entity.index;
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
                o->ready[count++]={e,entries(&q)[q.head].ticket};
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
}
