#include "simulation/actors/mobility.hpp"
#include "simulation/actors/movement_detail.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <float.h>
#include <stdint.h>

namespace veingine::examples::veinbash {
namespace detail {
namespace {
bool rebuild_route(Actors *a,RouteSlot &route,const TerrainMap *map,bool revision_change=false){
    bump(a->stats.route_builds);if(revision_change)bump(a->stats.route_rebuilds);
    return flow_build(route.field,map,route.goal,route.radius)&&(!route.tree||flow_prepare_tree(route.field,map));
}
void mark_active(Actors *a) {
    for (uint32_t i = 0; i < a->config.max_routes; ++i) a->routes[i].active = false;
    for (uint32_t i = 0; i < a->count; ++i)
        if (auto *slot = route_slot(a, a->rows[i].order->route)) slot->active = true;
}
// Command-phase route bookkeeping must not overwrite access snapshot rows
// (their immutable spatial grid indexes those rows), nor dereference native
// columns borrowed before task structural mutations. Fresh query scope only.
template<typename Visit> bool visit_live_orders(Actors *a,Visit visit){
    const auto &w=*a->world;const ecs::EcsComponent ids[]{w.scene.local,w.movement,w.motion};
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(w.ecs,{ids,3},{&w.corpse,1},&query)!=ecs::ECS_OK)return false;
    ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t stride{};auto *orders=static_cast<MoveOrder *>(ecs::ecs_batch_column(&batch,w.movement,&stride));
        if(!orders||stride!=sizeof(MoveOrder))return false;
        for(uint32_t i=0;i<batch.count;++i)visit(batch.entities[i],orders[i]);
    }
    return status==ecs::ECS_END;
}
bool mark_active_live(Actors *a){
    for(uint32_t i=0;i<a->config.max_routes;++i)a->routes[i].active=false;
    return visit_live_orders(a,[&](ecs::EcsEntity,MoveOrder &order){
        if(auto *slot=route_slot(a,order.route))slot->active=true;
    });
}
// All active route slots may be held by the very selection issuing a new
// order. Reclaim an exclusively selected handle only after the new route
// and all formation slots have been validated in a separate transient field.
uint32_t exclusively_selected_route(Actors *a,uint32_t count){
    for(uint32_t i=0;i<a->config.max_routes;++i){a->routes[i].selected_only=true;a->routes[i].active=false;}
    if(!visit_live_orders(a,[&](ecs::EcsEntity entity,MoveOrder &order){
        if(auto *route=route_slot(a,order.route)){
            route->active=true;
            if(!selected(a,count,entity))route->selected_only=false;
        }
    }))return no_waypoint;
    for(uint32_t slot=0;slot<a->config.max_routes;++slot){
        const auto &r=a->routes[slot];
        if(r.generation!=UINT32_MAX&&r.active&&r.selected_only)return slot;
    }
    return no_waypoint;
}
// Rebuild invalidates the same derived waypoint state in both phases.
void invalidate_waypoints(MoveOrder &order){
    order.waypoint=no_waypoint;order.detour_goal=no_waypoint;order.detour_steps=0;order.direct_checked=false;
}
} // namespace
// Caller owns the world/map. Cache only shared
// target+clearance pairs; unused slots retain allocated scratch for reuse.
ActorStatus acquire_route(Actors *a, uint32_t goal, float radius, RouteHandle *out) {
    bump(a->stats.route_requests);
    uint64_t clearance{};
    if(!flow_clearance_key(a->world->map,radius,&clearance))return ACTORS_NO_PATH;
    const uint64_t revision = map_revision(a->world->map);
    uint32_t free_slot = UINT32_MAX;
    for (uint32_t i = 0; i < a->config.max_routes; ++i) {
        auto &route = a->routes[i];
        if (route.generation && route.goal == goal && route.clearance_key == clearance) {
            bump(a->stats.route_cache_hits);
            if (route.revision != revision) {
                route.valid = rebuild_route(a,route,a->world->map,true);
                route.revision = revision;
                if(!visit_live_orders(a,[&](ecs::EcsEntity,MoveOrder &order){
                    if(order.route.index==i&&order.route.generation==route.generation){
                        invalidate_waypoints(order);
                    }
                }))return ACTORS_INVALID;
            }
            if (!route.valid) return ACTORS_NO_PATH;
            *out = {i, route.generation};
            return ACTORS_OK;
        }
        if (!route.generation && free_slot == UINT32_MAX) free_slot = i;
    }
    // Free slots and same-goal cache hits never scan the population. Only a
    // full cache needs to reconcile live orders before reclaiming a field.
    if (free_slot == UINT32_MAX) {
        if(!mark_active_live(a))return ACTORS_INVALID;
        for (uint32_t i = 0; i < a->config.max_routes; ++i)
            if (!a->routes[i].active && a->routes[i].generation != UINT32_MAX) { free_slot = i; break; }
    }
    if (free_slot == UINT32_MAX){bump(a->stats.route_cache_full);return ACTORS_LIMIT;}
    auto &route = a->routes[free_slot];
    if (!route.field) {
        route.field = flow_create(map_cell_count(a->world->map), a->config.max_flow_bytes);
        if (!route.field) return ACTORS_LIMIT;
        a->stats.route_bytes += flow_allocated_bytes(route.field);
    }
    ++route.generation;
    route.goal = goal; route.radius = radius; route.clearance_key=clearance;route.revision = revision;route.tree=false;
    route.valid = rebuild_route(a,route,a->world->map);
    if (!route.valid) return ACTORS_NO_PATH;
    *out = {free_slot, route.generation};
    return ACTORS_OK;
}
bool update_routes(Actors *a) {
    const uint64_t revision = map_revision(a->world->map);
    if (a->last_map_revision == revision) return true;
    a->last_map_revision = revision;
    mark_active(a);
    for (uint32_t i = 0; i < a->config.max_routes; ++i) {
        auto &route = a->routes[i];
        route.replanned = route.active && route.revision != revision;
        if (!route.replanned) continue;
        route.valid = rebuild_route(a,route,a->world->map,true);
        route.revision = revision;
    }
    // One dense pass even when many fields were rebuilt; no route × actors scan.
    for (uint32_t j = 0; j < a->count; ++j)
        if (auto *route = route_slot(a, a->rows[j].order->route); route && route->replanned)
            invalidate_waypoints(*a->rows[j].order);
    return true;
}
ActorStatus acquire_selected_route(Actors *a,uint32_t goal,float radius,uint32_t count,
                                   RouteHandle *handle,RouteSlot *staged,RouteSlot **route){
    const auto *map=a->world->map;
    const auto acquired=acquire_route(a,goal,radius,handle);
    if(acquired==ACTORS_LIMIT){
        const uint32_t replacement=exclusively_selected_route(a,count);
        if(replacement==no_waypoint)return ACTORS_LIMIT;
        staged->field=flow_create(map_cell_count(map),a->config.max_flow_bytes);
        if(!staged->field)return ACTORS_LIMIT;
        staged->generation=a->routes[replacement].generation+1;
        staged->goal=goal;staged->radius=radius;staged->revision=map_revision(map);
        if(!flow_clearance_key(map,radius,&staged->clearance_key)||!rebuild_route(a,*staged,map)){flow_destroy(staged->field);*staged={};return ACTORS_NO_PATH;}
        staged->valid=true;*handle={replacement,staged->generation};
    }else if(acquired!=ACTORS_OK)return acquired;
    *route=staged->field?staged:route_slot(a,*handle);
    return *route?ACTORS_OK:ACTORS_INVALID;
}
void commit_selected_route(Actors *a,RouteHandle handle,RouteSlot &staged){
    if(staged.field){
        auto &slot=a->routes[handle.index];auto *old=slot.field;
        slot=staged;staged.field=nullptr;flow_destroy(old);
    }
}
} // namespace detail
using detail::no_waypoint;
using detail::destination;
using detail::length;
bool actors_route_progress(const Actors *a,ecs::EcsEntity actor,RouteProgress *out){
    if(!a||!out)return false;
    const auto *map=a->world->map;
    const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(a->world->ecs,actor,a->world->movement));
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,actor,a->world->scene.local));
    if(!m||!t||!m->route.generation||m->route.index>=a->config.max_routes)return false;
    const auto &route=a->routes[m->route.index];
    if(route.generation!=m->route.generation||!route.valid||route.revision!=map_revision(map))return false;
    uint32_t cell{},next{};
    uint64_t value{};
    if(!map_world_to_cell(map,t->translation.x,t->translation.z,&cell))return false;
    const auto status=flow_step_to(route.field,map,cell,destination(route,*m),&next,&value);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return false;
    float x{},z{};
    if(!map_cell_center(map,next,&x,&z))return false;
    const double d=length(double(x)-t->translation.x,double(z)-t->translation.z);
    if(!isfinite(d))return false;
    RouteProgress p{value,d};
    p.destination=destination(route,*m);
    if(!map_cell_center(map,p.destination,&x,&z))return false;
    p.target_metres=length(double(x)-t->translation.x,double(z)-t->translation.z);
    if(m->waypoint!=no_waypoint){
        if(!map_cell_center(map,m->waypoint,&x,&z))return false;
        p.waypoint_goal=m->waypoint;
        p.waypoint_metres=length(double(x)-t->translation.x,double(z)-t->translation.z);
    }
    if(!isfinite(p.target_metres)||!isfinite(p.waypoint_metres))return false;
    if(m->detour_goal!=no_waypoint&&m->detour_steps){
        p.detour_goal=m->detour_goal;p.detour_steps=m->detour_steps;
        if(m->waypoint!=no_waypoint){
            if(!map_cell_center(map,m->waypoint,&x,&z))return false;
            p.detour_metres=length(double(x)-t->translation.x,double(z)-t->translation.z);
        }else p.detour_metres=map_cell_size(map);
        if(!isfinite(p.detour_metres))return false;
    }
    *out=p;
    return true;
}
bool actors_route_stalled(const Actors *a,ecs::EcsEntity actor,uint64_t dt,uint64_t retry,RouteProgressTracker *tracker){
    if(!a||!tracker||!dt||!retry)return true;
    const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(a->world->ecs,actor,a->world->movement));
    if(!m||!world_motion(*a->world,actor))return true;
    auto &t=*tracker;const auto revision=map_revision(a->world->map);
    if(t.route!=m->route||t.revision!=revision){t={};t.route=m->route;t.revision=revision;}
    if(mobility_immobile(*a->world,actor))return false; // physical wait, not stalled path
    RouteProgress p{};
    bool improved=false;
    if(actors_route_progress(a,actor,&p)){
        const auto speed=world_effective_speed(*a->world,actor);if(!isfinite(speed))return true;
        const double threshold=fmax(DBL_EPSILON,fmin(double(map_cell_size(a->world->map))*.25,
            double(speed)*double(retry)*1e-9*.25));
        if(p.rank<t.best_rank){
            t.best_rank=p.rank;t.best_distance=p.metres;
            t.best_detour_goal=t.best_waypoint_goal=UINT32_MAX;improved=true;
        }else if(p.rank==t.best_rank&&t.best_distance-p.metres>=threshold){
            t.best_distance=p.metres;improved=true;
        }
        // A straight path can legitimately leave the parent tree. Track
        // physical progress toward the actual destination independently;
        // never reset that best distance simply by toggling route modes.
        if(p.waypoint_goal==p.destination){
            if(!t.target_observed){t.best_target_distance=p.target_metres;t.target_observed=true;}
            else if(t.best_target_distance-p.target_metres>=threshold){
                t.best_target_distance=p.target_metres;t.best_detour_goal=UINT32_MAX;improved=true;
            }
        }else if(!p.detour_steps&&p.waypoint_goal!=UINT32_MAX){
            if(t.best_waypoint_goal==UINT32_MAX){
                t.best_waypoint_goal=p.waypoint_goal;t.best_waypoint_distance=p.waypoint_metres;
            }else if(t.best_waypoint_goal==p.waypoint_goal&&t.best_waypoint_distance-p.waypoint_metres>=threshold){
                t.best_waypoint_distance=p.waypoint_metres;improved=true;
            }
        }
        if(p.detour_steps){
            if(t.best_detour_goal==UINT32_MAX){
                t.best_detour_goal=p.detour_goal;t.best_detour_steps=p.detour_steps;t.best_detour_distance=p.detour_metres;
            }else if(t.best_detour_goal==p.detour_goal&&
                     (p.detour_steps<t.best_detour_steps||
                      (p.detour_steps==t.best_detour_steps&&t.best_detour_distance-p.detour_metres>=threshold))){
                t.best_detour_steps=p.detour_steps;t.best_detour_distance=p.detour_metres;improved=true;
            }
        }
    }
    t.stalled_ns=improved?0:dt>UINT64_MAX-t.stalled_ns?UINT64_MAX:t.stalled_ns+dt;
    return t.stalled_ns>=retry;
}
} // namespace veingine::examples::veinbash
