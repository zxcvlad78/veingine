#include "actor_detail.hpp"
#include "content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/jobs/dispatch.hpp"
#include <math.h>
#include <stdint.h>

namespace veingine::examples::veinbash {
namespace {
constexpr uint32_t no_waypoint = UINT32_MAX; // sentinel, never a valid terrain cell
// Scratch flag bits, not gameplay state. A successful proposal carries whether
// it landed exactly on its current waypoint into the publication phase.
constexpr uint8_t proposal_valid = 1, proposal_reached_waypoint = 2;
// Endpoints originate as finite binary32 world coordinates. Their differences
// and squared sum are far inside binary64 range; no hypot overflow scaling
// is needed in this hot loop.
double length(double x, double z) { return sqrt(x * x + z * z); }
bool owns(const World &w, ecs::EcsEntity owner, ecs::EcsEntity entity, float *radius) {
    const auto *actor = static_cast<const Actor *>(ecs::ecs_get_const(w.ecs, entity, w.actor));
    if (!actor || !detail::same(actor->owner, owner) || actor->definition >= w.content->actor_count ||
        !ecs::ecs_has(w.ecs, entity, w.movement)) return false;
    if (radius) *radius = w.content->actors[actor->definition].radius;
    return true;
}
RouteSlot *route_slot(Actors *a, RouteHandle handle) {
    if (!handle.generation || handle.index >= a->config.max_routes) return nullptr;
    auto &s = a->routes[handle.index];
    return s.generation == handle.generation ? &s : nullptr;
}
void mark_active(Actors *a) {
    for (uint32_t i = 0; i < a->config.max_routes; ++i) a->routes[i].active = false;
    for (uint32_t i = 0; i < a->count; ++i)
        if (auto *slot = route_slot(a, a->rows[i].order->route)) slot->active = true;
}
// Caller owns the world/map. Cache only shared
// target+clearance pairs; unused slots retain allocated scratch for reuse.
ActorStatus acquire_route(Actors *a, uint32_t goal, float radius, RouteHandle *out) {
    const uint64_t revision = map_revision(a->world->map);
    uint32_t free_slot = UINT32_MAX;
    for (uint32_t i = 0; i < a->config.max_routes; ++i) {
        auto &route = a->routes[i];
        if (route.generation && route.goal == goal && route.radius == radius) {
            if (route.revision != revision) {
                if (!detail::collect(a)) return ACTORS_INVALID;
                route.valid = flow_build(route.field, a->world->map, goal, radius);
                route.revision = revision;
                for (uint32_t j = 0; j < a->count; ++j)
                    if (a->rows[j].order->route.index == i &&
                        a->rows[j].order->route.generation == route.generation)
                        { a->rows[j].order->waypoint = no_waypoint;
                          a->rows[j].order->detour_goal = no_waypoint; }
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
        if (!detail::collect(a)) return ACTORS_INVALID;
        mark_active(a);
        for (uint32_t i = 0; i < a->config.max_routes; ++i)
            if (!a->routes[i].active && a->routes[i].generation != UINT32_MAX) { free_slot = i; break; }
    }
    if (free_slot == UINT32_MAX) return ACTORS_LIMIT;
    auto &route = a->routes[free_slot];
    if (!route.field) {
        route.field = flow_create(map_cell_count(a->world->map), a->config.max_flow_bytes);
        if (!route.field) return ACTORS_LIMIT;
        a->stats.route_bytes += flow_allocated_bytes(route.field);
    }
    ++route.generation;
    route.goal = goal; route.radius = radius; route.revision = revision;
    route.valid = flow_build(route.field, a->world->map, goal, radius);
    if (!route.valid) return ACTORS_NO_PATH;
    *out = {free_slot, route.generation};
    return ACTORS_OK;
}
// Squared minimal distance of two points moving linearly over the same tick.
// A stationary other actor is represented by b==b_end.
bool paths_overlap(const spatial::Point &a, const spatial::Point &a_end,
                   const spatial::Point &b, const spatial::Point &b_end, double radius) {
    const double x = double(a.x) - b.x, z = double(a.z) - b.z;
    const double vx = (double(a_end.x) - a.x) - (double(b_end.x) - b.x);
    const double vz = (double(a_end.z) - a.z) - (double(b_end.z) - b.z);
    const double speed2 = vx * vx + vz * vz;
    const double t = speed2 > 0 ? fmax(0., fmin(1., -(x * vx + z * vz) / speed2)) : 0.;
    const double cx = x + vx * t, cz = z + vz * t;
    return cx * cx + cz * cz < radius * radius;
}
bool identical_position(const spatial::Point &a, const spatial::Point &b) { return a.x == b.x && a.z == b.z; }
struct Visit { const Actors *a; uint32_t row; };
bool less_entity(ecs::EcsEntity a, ecs::EcsEntity b) {
    return a.index < b.index || (a.index == b.index && a.generation < b.generation);
}
bool nonconflicting(const spatial::Point *other, void *opaque) {
    const auto &v = *static_cast<const Visit *>(opaque);
    const uint32_t j = uint32_t(other->key), i = v.row;
    if (i == j) return true;
    if (!less_entity(v.a->rows[j].entity, v.a->rows[i].entity)) return true;
    const auto &b = v.a->old_positions[j];
    const auto &b_end = v.a->proposed[j];
    return !paths_overlap(v.a->old_positions[i], v.a->proposed[i], b, b_end,
                          double(v.a->rows[i].radius) + v.a->rows[j].radius);
}
enum SweepStatus { SWEEP_CLEAR, SWEEP_TERRAIN, SWEEP_STATIONARY, SWEEP_OTHER };
struct StationaryVisit {
    const Actors *a;
    const spatial::Point *from, *to;
    uint32_t row;
    bool stationary{};
};
bool clear_stationary_sweep(const spatial::Point *other,void *opaque) {
    auto &v=*static_cast<StationaryVisit *>(opaque);
    const uint32_t j=uint32_t(other->key);
    if(j==v.row)return true;
    const auto &b=v.a->old_positions[j];
    if(!paths_overlap(*v.from,*v.to,b,b,double(v.a->rows[v.row].radius)+v.a->rows[j].radius))
        return true;
    // Route handle is immutable during parallel planning. Do not read another
    // actor's concurrently updated waypoint/detour state.
    v.stationary=!v.a->rows[j].order->route.generation;
    return false;
}
SweepStatus sweep(const Actors *a,uint32_t i,const spatial::Point &from,const spatial::Point &to) {
    const double dx=double(to.x)-from.x,dz=double(to.z)-from.z;
    const double center_x=double(from.x)+dx*.5,center_z=double(from.z)+dz*.5;
    const float mid_x=float(center_x),mid_z=float(center_z);
    const double ex=fabs(double(mid_x)-center_x),ez=fabs(double(mid_z)-center_z);
    const float radius=a->rows[i].radius;
    const float swept_w=detail::conservative_radius(2.*radius+fabs(dx)+2.*ex);
    const float swept_d=detail::conservative_radius(2.*radius+fabs(dz)+2.*ez);
    if(!map_footprint_clear(a->world->map,mid_x,mid_z,swept_w,swept_d))return SWEEP_TERRAIN;
    const float search=detail::conservative_radius(double(radius)+a->max_radius+
        length(dx,dz)*.5+length(ex,ez));
    StationaryVisit visit{a,&from,&to,i};
    const auto result=spatial::grid_visit_radius(a->grid,mid_x,mid_z,search,clear_stationary_sweep,&visit);
    if(result.status!=spatial::SPATIAL_OK)return SWEEP_OTHER;
    return !result.stopped?SWEEP_CLEAR:visit.stationary?SWEEP_STATIONARY:SWEEP_OTHER;
}
struct DetourResult { uint32_t goal, waypoint; };
// This bounded spatial-work budget is deliberately not a gameplay radius.
// It repairs nearby occupied flow waypoints without a full pathfinder per unit.
constexpr uint32_t detour_near_ring=2,detour_max_ring=4,
    detour_side=2*detour_max_ring+1,detour_cells=detour_side*detour_side;
struct DetourNode { uint32_t cell, first; };
// Breadth-first local graph over cell centers, plus virtual actual start.
// Every explored edge checks the same swept terrain and spatial collision
// used for real movement. Stable cardinal neighbor order breaks ties.
bool detour_search(const Actors *a,uint32_t row,const RouteSlot &route,uint32_t cell,uint32_t desired,
                   uint32_t ring,DetourResult *out) {
    const auto *map=a->world->map;
    const auto &p=a->old_positions[row];
    const uint32_t columns=map_columns(map),rows=map_rows(map),cx=cell%columns,cz=cell/columns;
    const uint32_t x0=cx>ring?cx-ring:0,z0=cz>ring?cz-ring:0;
    const uint32_t x1=uint32_t(fmin(double(columns),double(cx)+ring+1));
    const uint32_t z1=uint32_t(fmin(double(rows),double(cz)+ring+1));
    bool seen[detour_cells]{};
    DetourNode queue[detour_cells]{};
    uint32_t head=0,tail=0,unused{};
    uint64_t initial{};
    if(flow_next(route.field,map,cell,&unused,&initial)==FlowStatus::unreachable)return false;
    auto enqueue=[&](uint32_t next,const spatial::Point &from,uint32_t first) {
        const uint32_t x=next%columns,z=next/columns;
        if(x<x0||x>=x1||z<z0||z>=z1)return;
        const uint32_t index=(x-x0)+(z-z0)*detour_side;
        if(seen[index])return;
        uint32_t ignored{};
        const auto status=flow_next(route.field,map,next,&ignored);
        if(status!=FlowStatus::step&&status!=FlowStatus::reached)return;
        spatial::Point to{row,0,0};
        if(!map_cell_center(map,next,&to.x,&to.z)||sweep(a,row,from,to)!=SWEEP_CLEAR)return;
        seen[index]=true;
        if(first==no_waypoint&&!identical_position(p,to))first=next;
        queue[tail++]={next,first}; // each local cell enqueued at most once
    };
    auto adjacent=[&](uint32_t from,const spatial::Point &position,uint32_t first) {
        const uint32_t x=from%columns,z=from/columns;
        if(z>z0)enqueue(from-columns,position,first);
        if(x+1<x1)enqueue(from+1,position,first);
        if(z+1<z1)enqueue(from+columns,position,first);
        if(x>x0)enqueue(from-1,position,first);
    };
    // A unit may be between centers when a collision is first encountered.
    // Prefer a direct safe step to an adjacent center; current center remains
    // another valid edge to retreat around a close blocker.
    adjacent(cell,p,no_waypoint);
    enqueue(cell,p,no_waypoint);
    while(head<tail){
        const auto n=queue[head++];
        uint64_t distance{};
        const auto status=flow_next(route.field,map,n.cell,&unused,&distance);
        if(n.first!=no_waypoint&&(status==FlowStatus::step||status==FlowStatus::reached)&&
           (desired==no_waypoint?distance<initial:n.cell==desired)){
            *out={n.cell,n.first};
            return true;
        }
        spatial::Point center{row,0,0};
        if(!map_cell_center(map,n.cell,&center.x,&center.z))return false;
        adjacent(n.cell,center,n.first);
    }
    return false;
}
bool detour(const Actors *a,uint32_t row,const RouteSlot &route,uint32_t cell,uint32_t desired,DetourResult *out) {
    // Pay only for the small neighborhood on ordinary encounters. A deeper
    // stationary formation can require one wider, still strictly bounded repair.
    return detour_search(a,row,route,cell,desired,detour_near_ring,out)||
           detour_search(a,row,route,cell,desired,detour_max_ring,out);
}
struct TickContext { Actors *a; double dt; };
void plan_moves(void *opaque, size_t begin, size_t end) {
    const auto &ctx = *static_cast<const TickContext *>(opaque);
    auto *a = ctx.a;
    for (size_t n = begin; n < end; ++n) {
        const uint32_t i = uint32_t(n);
        auto &row = a->rows[i];
        const auto &p = a->old_positions[i];
        a->proposed[i] = p;
        a->accepted[i] = 0;
        a->states[i] = row.order->state;
        if (!row.order->route.generation) continue;
        const auto *route = route_slot(a, row.order->route);
        if (!route) { a->states[i] = MOVE_STALE; continue; }
        if (!route->valid) { a->states[i] = MOVE_NO_PATH; continue; }
        uint32_t cell{}, next{};
        if (!map_world_to_cell(a->world->map, p.x, p.z, &cell)) { a->states[i] = MOVE_NO_PATH; continue; }
        const auto flow = flow_next(route->field, a->world->map, cell, &next);
        if (flow == FlowStatus::unreachable || flow == FlowStatus::invalid) {
            a->states[i] = MOVE_NO_PATH; continue;
        }
        if (flow == FlowStatus::stale) { a->states[i] = MOVE_STALE; continue; }
        float x{},z{};
        uint32_t waypoint=row.order->waypoint;
        if(waypoint==no_waypoint){
            if(row.order->detour_goal!=no_waypoint){
                DetourResult repair{};
                // A retained target may become occupied between waypoints,
                // or leave the recentered bounded search after a retreat.
                // Replan monotonically toward a new progress cell before
                // declaring a blocked route to the logistics system.
                if(!detour(a,i,*route,cell,row.order->detour_goal,&repair)&&
                   !detour(a,i,*route,cell,no_waypoint,&repair)){
                    row.order->detour_goal=no_waypoint;
                    a->states[i]=MOVE_BLOCKED;
                    continue;
                }
                row.order->detour_goal=repair.goal;
                waypoint=repair.waypoint;
            }else{
                // Ordinary flow keeps the original orthogonal cell-centered path.
                if(!map_cell_center(a->world->map,cell,&x,&z)){a->states[i]=MOVE_STALE;continue;}
                waypoint=(p.x==x&&p.z==z)?next:cell;
            }
            row.order->waypoint=waypoint;
        }
        if(!map_cell_center(a->world->map,waypoint,&x,&z)){a->states[i]=MOVE_STALE;continue;}
        const double budget=double(a->world->content->actors[row.actor->definition].speed)*ctx.dt;
        if(budget<=0){a->states[i]=MOVE_BLOCKED;continue;}
        auto &proposal=a->proposed[i];
        auto advance=[&](){
            const double dx=double(x)-p.x,dz=double(z)-p.z,distance=length(dx,dz);
            if(distance<=budget){proposal.x=x;proposal.z=z;}
            else{proposal.x=float(double(p.x)+dx*(budget/distance));
                 proposal.z=float(double(p.z)+dz*(budget/distance));}
        };
        if(p.x==x&&p.z==z){
            row.order->waypoint=no_waypoint;
            if(waypoint==row.order->detour_goal)row.order->detour_goal=no_waypoint;
            a->states[i]=waypoint==route->goal?MOVE_ARRIVED:MOVE_TRAVELLING;
            continue;
        }
        advance();
        if(identical_position(p,proposal)){a->states[i]=MOVE_BLOCKED;continue;}
        auto status=sweep(a,i,p,proposal);
        if(status==SWEEP_STATIONARY){
            DetourResult repair{};
            // On a changed stationary obstruction first try to preserve the
            // existing repair target; otherwise find a new progress cell.
            if(detour(a,i,*route,cell,row.order->detour_goal,&repair)||
               (row.order->detour_goal!=no_waypoint&&detour(a,i,*route,cell,no_waypoint,&repair))){
                row.order->detour_goal=repair.goal;
                row.order->waypoint=waypoint=repair.waypoint;
                if(!map_cell_center(a->world->map,waypoint,&x,&z)){a->states[i]=MOVE_STALE;continue;}
                advance();
                status=identical_position(p,proposal)?SWEEP_OTHER:sweep(a,i,p,proposal);
            }
        }
        if(status!=SWEEP_CLEAR){proposal=p;a->states[i]=MOVE_BLOCKED;continue;}
        const bool reached = proposal.x == x && proposal.z == z;
        a->states[i] = reached && waypoint == route->goal ? MOVE_ARRIVED : MOVE_TRAVELLING;
        a->accepted[i] = proposal_valid | (reached ? proposal_reached_waypoint : 0);
    }
}
void resolve_moves(void *opaque, size_t begin, size_t end) {
    auto *a = static_cast<Actors *>(opaque);
    for (size_t n = begin; n < end; ++n) {
        const uint32_t i = uint32_t(n);
        if (!a->accepted[i]) continue;
        const auto &p = a->proposed[i];
        const auto step = length(double(p.x) - a->old_positions[i].x, double(p.z) - a->old_positions[i].z);
        const float radius = detail::conservative_radius(double(a->rows[i].radius) + a->max_radius + step + a->max_step);
        Visit visit{a, i};
        const auto result = spatial::grid_visit_radius(a->grid, p.x, p.z, radius, nonconflicting, &visit);
        if (result.status != spatial::SPATIAL_OK || result.stopped) {
            a->accepted[i] = 0;
            a->states[i] = MOVE_BLOCKED;
        }
    }
}
bool dispatch(Actors *a, jobs::JobPool *pool, jobs::JobRangeFn fn, void *context) {
    if (!a->count) return true;
    if (!pool) { fn(context, 0, a->count); return true; }
    return jobs::job_parallel_for(pool, a->count, a->config.estimated_move_cost,
                                  jobs::job_auto, fn, context).status == jobs::job_ok;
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
        route.valid = flow_build(route.field, a->world->map, route.goal, route.radius);
        route.revision = revision;
    }
    // One dense pass even when many fields were rebuilt; no route × actors scan.
    for (uint32_t j = 0; j < a->count; ++j)
        if (auto *route = route_slot(a, a->rows[j].order->route); route && route->replanned)
            { a->rows[j].order->waypoint = no_waypoint;
              a->rows[j].order->detour_goal = no_waypoint; }
    return true;
}
} // namespace
ActorStatus actors_move(Actors *a, ecs::EcsEntity owner, const ecs::EcsEntity *units, uint32_t count,
                        float x, float z) {
    if (!a || !units || !count || !ecs::ecs_has(a->world->ecs, owner, a->world->player))
        return ACTORS_INVALID;
    if (count > a->config.max_actors) return ACTORS_INVALID;
    float radius = 0;
    for (uint32_t i = 0; i < count; ++i) {
        float member_radius{};
        if (!owns(*a->world, owner, units[i], &member_radius)) return ACTORS_INVALID;
        radius = fmaxf(radius, member_radius);
    }
    uint32_t goal{};
    if (!map_world_to_cell(a->world->map, x, z, &goal)) return ACTORS_NO_PATH;
    RouteHandle route{};
    const auto status = acquire_route(a, goal, radius, &route);
    if (status != ACTORS_OK) return status;
    const MoveOrder order{route, no_waypoint, MOVE_TRAVELLING};
    for (uint32_t i = 0; i < count; ++i)
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK)
            return ACTORS_INVALID;
    return ACTORS_OK;
}
ActorStatus actors_stop(Actors *a, ecs::EcsEntity owner, const ecs::EcsEntity *units, uint32_t count) {
    if (!a || !units || !count || !ecs::ecs_has(a->world->ecs, owner, a->world->player)) return ACTORS_INVALID;
    for (uint32_t i = 0; i < count; ++i) if (!owns(*a->world, owner, units[i], nullptr)) return ACTORS_INVALID;
    const MoveOrder order{};
    for (uint32_t i = 0; i < count; ++i)
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK) return ACTORS_INVALID;
    return ACTORS_OK;
}
bool actors_tick(Actors *a, float dt, jobs::JobPool *pool) {
    if (!a || !isfinite(dt) || dt <= 0 || !ecs::ecs_lock_structure(a->world->ecs)) return false;
    bool ok = detail::collect(a);
    if (ok && !a->has_route) {
        auto &stats = a->stats;
        stats.actors = a->count;
        stats.travelling = stats.moved = stats.blocked = stats.arrived = stats.unreachable = 0;
        for (uint32_t i = 0; i < a->count; ++i) {
            stats.arrived += a->rows[i].order->state == MOVE_ARRIVED;
            stats.blocked += a->rows[i].order->state == MOVE_BLOCKED;
            stats.unreachable += a->rows[i].order->state == MOVE_NO_PATH;
        }
        ecs::ecs_unlock_structure(a->world->ecs);
        return true;
    }
    if (ok) ok = detail::rebuild(a, a->old_positions, a->count) && update_routes(a);
    TickContext context{a, dt};
    if (ok) ok = dispatch(a, pool, plan_moves, &context);
    if (ok) {
        double max_step = 0;
        for (uint32_t i = 0; i < a->count; ++i)
            if (a->accepted[i]) max_step = fmax(max_step, length(double(a->proposed[i].x) - a->old_positions[i].x,
                                                               double(a->proposed[i].z) - a->old_positions[i].z));
        a->max_step = detail::conservative_radius(max_step);
        if (max_step > 0) ok = detail::rebuild(a, a->proposed, a->count) && dispatch(a, pool, resolve_moves, a);
    }
    if (ok) {
        auto &stats = a->stats;
        stats.actors = a->count;
        stats.travelling = stats.moved = stats.blocked = stats.arrived = stats.unreachable = 0;
        for (uint32_t i = 0; i < a->count; ++i) {
            auto &row = a->rows[i];
            if (a->accepted[i]) {
                const auto &p = a->proposed[i];
                float elevation{};
                if (!map_sample(a->world->map,p.x,p.z,&elevation)) { ok=false; break; }
                row.transform->translation = {p.x,elevation,p.z};
                ++stats.moved;
                if (a->accepted[i] & proposal_reached_waypoint) {
                    if(row.order->waypoint==row.order->detour_goal)row.order->detour_goal=no_waypoint;
                    row.order->waypoint = no_waypoint;
                }
            }
            row.order->state = a->states[i];
            switch (row.order->state) {
            case MOVE_TRAVELLING: ++stats.travelling; break;
            case MOVE_BLOCKED: ++stats.blocked; break;
            case MOVE_NO_PATH: ++stats.unreachable; break;
            case MOVE_ARRIVED: ++stats.arrived; row.order->route = {}; row.order->detour_goal=no_waypoint; break;
            case MOVE_STALE: row.order->route = {}; row.order->detour_goal=no_waypoint; break;
            case MOVE_IDLE: break;
            }
        }
    }
    ecs::ecs_unlock_structure(a->world->ecs);
    return ok;
}
} // namespace veingine::examples::veinbash
