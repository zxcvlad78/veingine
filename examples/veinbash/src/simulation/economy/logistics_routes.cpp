#include "simulation/economy/logistics_detail.hpp"
#include "simulation/actors/mobility.hpp"

namespace veingine::examples::veinbash {
namespace logistics_detail {
static LogisticsStatus route_status(ActorStatus s) {
    switch (s) {
    case ACTORS_OK:
        return LOGISTICS_OK;
    case ACTORS_NO_PATH:
        return LOGISTICS_NO_PATH;
    case ACTORS_LIMIT:
        return LOGISTICS_LIMIT;
    case ACTORS_OCCUPIED:
        return LOGISTICS_BLOCKED;
    default:
        return LOGISTICS_INVALID;
    }
}
LogisticsPhase source_travel(const LogisticsTask &t) {
    return t.kind == LOGISTICS_HAUL ? LOGISTICS_TO_SOURCE : LOGISTICS_TO_DEPOSIT;
}
LogisticsPhase source_work(const LogisticsTask &t) {
    return t.kind == LOGISTICS_HAUL ? LOGISTICS_LOADING : LOGISTICS_EXTRACTING;
}
void pause(LogisticsTask &t, LogisticsStatus s) {
    t.phase = LOGISTICS_PAUSED;
    t.status = s;
    t.elapsed_ns = 0;
    t.queued_access=false;t.release_pending=false;
}
bool stop_owned_route(Logistics *l, ecs::EcsEntity actor, const LogisticsTask &t) {
    const auto *m = get<MoveOrder>(l, actor, l->world->movement);
    if (!m || (m->route != t.route))
        return false;
    return actors_stop(l->actors, t.owner, &actor, 1) == ACTORS_OK;
}
LogisticsStatus start_route(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t, bool storage) {
    LogisticsAccess p{};
    if (!(storage ? storage_point(l, t, &p) : source_point(l, t, &p))) {
        stop_owned_route(l,actor,t);pause(t, LOGISTICS_STALE);return t.status;
    }
    t.elapsed_ns=0;t.status=LOGISTICS_OK;t.queued_access=false;t.progress={};t.failed_access={};
    if (near(l, actor, p)) {
        if (actors_stop(l->actors, t.owner, &actor, 1) != ACTORS_OK) {
            pause(t, LOGISTICS_STALE);return t.status;
        }
        t.route = {};
        t.phase = storage ? LOGISTICS_DELIVERING : source_work(t);
        return LOGISTICS_OK;
    }
    const auto result=actors_move_access(l->actors,t.owner,actor,p.x,p.z,p.range);
    t.phase=storage?LOGISTICS_TO_STORAGE:source_travel(t);
    if(result==ACTORS_OK){
        t.route=get<MoveOrder>(l,actor,l->world->movement)->route;
        return LOGISTICS_OK;
    }
    if((result==ACTORS_OCCUPIED||result==ACTORS_LIMIT)&&l->defs->blocked_retry_ns){
        // Do not hold the previous warehouse/deposit's interaction slot
        // while waiting for the next one. Physically approach a distinct
        // staging cell outside the target circle, then retry reservation.
        t.queued_access=true;t.status=route_status(result);
        LogisticsAccess previous{};
        const bool at_previous=(storage?source_point(l,t,&previous):storage_point(l,t,&previous))&&near(l,actor,previous);
        if(actors_leave_access(l->actors,t.owner,actor,p.x,p.z,p.range,
             previous.x,previous.z,at_previous?previous.range:0)==ACTORS_OK){
            t.route=get<MoveOrder>(l,actor,l->world->movement)->route;
        }else{
            if(actors_stop(l->actors,t.owner,&actor,1)!=ACTORS_OK){pause(t,LOGISTICS_STALE);return t.status;}
            t.route={};
        }
        return LOGISTICS_OK; // accepted order, explicit waiting state; no remote work
    }
    stop_owned_route(l,actor,t);pause(t,route_status(result));return t.status;
}
static void release_access(Logistics *l,ecs::EcsEntity actor,LogisticsTask &t,LogisticsAccess p){
    const auto result=actors_leave_access(l->actors,t.owner,actor,p.x,p.z,p.range);
    t.elapsed_ns=0;t.progress={};
    if(result==ACTORS_OK){
        t.route=get<MoveOrder>(l,actor,l->world->movement)->route;
        t.release_pending=true;t.status=LOGISTICS_OK;
    }else{
        t.route={};t.release_pending=l->defs->blocked_retry_ns!=0;
        t.status=result==ACTORS_LIMIT?LOGISTICS_LIMIT:LOGISTICS_BLOCKED;
    }
}
void finish_work(Logistics *l,ecs::EcsEntity actor,LogisticsTask &t,bool storage,bool release){
    t.phase=LOGISTICS_COMPLETE;t.status=LOGISTICS_OK;t.route={};t.queued_access=false;
    t.release_pending=false;t.release_storage=storage;t.elapsed_ns=0;
    LogisticsAccess p{};
    if(release&&(storage?storage_point(l,t,&p):source_point(l,t,&p))&&near(l,actor,p))
        release_access(l,actor,t,p);
}
void tick_release(Logistics *l,ecs::EcsEntity actor,LogisticsTask &t,uint64_t dt){
    if(!t.release_pending)return;
    LogisticsAccess p{};
    const auto *m=get<MoveOrder>(l,actor,l->world->movement);
    auto done=[&](){t.release_pending=false;t.route={};t.elapsed_ns=0;t.status=LOGISTICS_OK;};
    if(!actor_owned(l,actor,t.owner)||!m||!(t.release_storage?storage_point(l,t,&p):source_point(l,t,&p))){
        stop_owned_route(l,actor,t);t.release_pending=false;t.status=LOGISTICS_STALE;return;
    }
    if(t.route.generation){
        if((m->route != t.route)){
            // Arrival or an explicit player/caller stop/new order both end
            // our responsibility; never override a newly accepted move.
            done();return;
        }
        const bool stalled=l->defs->blocked_retry_ns?
            actors_route_stalled(l->actors,actor,dt,l->defs->blocked_retry_ns,&t.progress):
            (m->state==MOVE_BLOCKED||m->state==MOVE_NO_PATH||m->state==MOVE_STALE);
        if(!stalled)return;
        if(!stop_owned_route(l,actor,t)){done();return;}
        t.route={};t.elapsed_ns=0;
        if(!near(l,actor,p)){done();return;}
        if(!l->defs->blocked_retry_ns){t.release_pending=false;t.status=LOGISTICS_BLOCKED;return;}
        release_access(l,actor,t,p);return;
    }
    if(m->route.generation||m->state!=MOVE_IDLE||!near(l,actor,p)){done();return;}
    if(mobility_immobile(*l->world,actor))return;
    t.elapsed_ns=elapsed(t.elapsed_ns,dt);
    if(t.elapsed_ns>=l->defs->blocked_retry_ns)release_access(l,actor,t,p);
}

} // namespace logistics_detail
} // namespace veingine::examples::veinbash
