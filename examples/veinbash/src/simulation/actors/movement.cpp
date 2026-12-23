#include "simulation/actors/actor_detail.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/jobs/dispatch.hpp"
#include <math.h>
#include <float.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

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
bool owns(const World &w, ecs::EcsEntity owner, ecs::EcsEntity entity, float *radius,bool allow_dead=false) {
    if (!world_motion(w,entity)||(!allow_dead&&!world_alive(w,entity))||world_owner(w,entity)!=owner||
        !ecs::ecs_has(w.ecs, entity, w.movement)) return false;
    if (radius){
        *radius=actor_collision_radius(w,entity);
        if(!isfinite(*radius))return false;
    }
    return true;
}
RouteSlot *route_slot(Actors *a, RouteHandle handle) {
    if (!handle.generation || handle.index >= a->config.max_routes) return nullptr;
    auto &s = a->routes[handle.index];
    return s.generation == handle.generation ? &s : nullptr;
}
void bump(uint64_t &v){if(v!=UINT64_MAX)++v;}
bool rebuild_route(Actors *a,RouteSlot &route,const TerrainMap *map,bool revision_change=false){
    bump(a->stats.route_builds);if(revision_change)bump(a->stats.route_rebuilds);
    return flow_build(route.field,map,route.goal,route.radius)&&(!route.tree||flow_prepare_tree(route.field,map));
}
uint32_t destination(const RouteSlot &route,const MoveOrder &order){
    return order.destination==no_waypoint?route.goal:order.destination;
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
                        order.waypoint=no_waypoint;order.detour_goal=no_waypoint;order.detour_steps=0;order.direct_checked=false;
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
    uint32_t blocker{UINT32_MAX};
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
    v.blocker=j;
    return false;
}
bool terrain_sweep(const TerrainMap *map,float radius,const spatial::Point &from,const spatial::Point &to){
    // World positions and radius originate as binary32; binary64 endpoint
    // bounds avoid rounding up a width and accidentally rejecting contact.
    return map_bounds_clear(map,fmin(double(from.x),to.x)-radius,fmin(double(from.z),to.z)-radius,
                            fmax(double(from.x),to.x)+radius,fmax(double(from.z),to.z)+radius);
}
SweepStatus sweep_actors(const Actors *a,uint32_t i,const spatial::Point &from,const spatial::Point &to,uint32_t *blocking=nullptr){
    if(blocking)*blocking=UINT32_MAX;
    const double dx=double(to.x)-from.x,dz=double(to.z)-from.z;
    const double cx=double(from.x)+dx*.5,cz=double(from.z)+dz*.5;
    const float mx=float(cx),mz=float(cz);
    const double ex=fabs(double(mx)-cx),ez=fabs(double(mz)-cz);
    const float search=detail::conservative_radius(double(a->rows[i].radius)+a->max_radius+
        length(dx,dz)*.5+length(ex,ez));
    StationaryVisit visit{a,&from,&to,i};
    const auto result=spatial::grid_visit_radius(a->grid,mx,mz,search,clear_stationary_sweep,&visit);
    if(result.status!=spatial::SPATIAL_OK)return SWEEP_OTHER;
    if(blocking&&result.stopped)*blocking=visit.blocker;
    return !result.stopped?SWEEP_CLEAR:visit.stationary?SWEEP_STATIONARY:SWEEP_OTHER;
}
SweepStatus sweep(const Actors *a,uint32_t i,const spatial::Point &from,const spatial::Point &to,uint32_t *blocking=nullptr) {
    if(blocking)*blocking=UINT32_MAX;
    if(!terrain_sweep(a->world->map,a->rows[i].radius,from,to))return SWEEP_TERRAIN;
    return sweep_actors(a,i,from,to,blocking);
}
// Integrate real weighted distance along the segment, splitting at every
// crossed cell boundary. Each portion uses the existing conservative
// swept footprint, so skipping flow waypoints cannot cut blocked corners.
// Uniform open terrain is a convex rectangle: only endpoint clearance is
// necessary, giving the large empty-map/100k formation a constant-time LOS.
bool terrain_line_cost(const TerrainMap *map,const FlowField *field,float radius,const spatial::Point &from,
                       const spatial::Point &to,uint16_t uniform,double *out){
    const double dx=double(to.x)-from.x,dz=double(to.z)-from.z,cell=map_cell_size(map);
    const double distance=length(dx,dz)/cell;
    if(!isfinite(distance))return false;
    uint32_t first{},last{};
    if(!map_world_to_cell(map,from.x,from.z,&first)||!map_world_to_cell(map,to.x,to.z,&last))return false;
    auto in_graph=[&](uint32_t c){uint32_t next{};const auto state=flow_next(field,map,c,&next);
        return state==FlowStatus::step||state==FlowStatus::reached;};
    if(!in_graph(first)||!in_graph(last))return false;
    if(uniform){
        // Both actual swept bounds and the shared graph's rectangular centre
        // domain are convex on a fully uniform unobstructed map.
        if(!terrain_sweep(map,radius,from,from)||!terrain_sweep(map,radius,to,to))return false;
        *out=distance*uniform;return true;
    }
    const uint32_t columns=map_columns(map),rows=map_rows(map);
    const double gx=double(from.x)/cell+columns*.5,gz=double(from.z)/cell+rows*.5;
    const double vx=dx/cell,vz=dz/cell;
    const int64_t sx=vx>0?1:vx<0?-1:0,sz=vz>0?1:vz<0?-1:0;
    int64_t x=first%columns,z=first/columns;
    double tx=sx?(double(x+(sx>0))-gx)/vx:INFINITY;
    double tz=sz?(double(z+(sz>0))-gz)/vz:INFINITY;
    const double step_x=sx?fabs(1/vx):INFINITY,step_z=sz?fabs(1/vz):INFINITY;
    double t=0,cost=0;spatial::Point previous=from;
    const uint64_t limit=uint64_t(columns)+rows+1;
    for(uint64_t i=0;i<limit;++i){
        if(x<0||x>=columns||z<0||z>=rows)return false;
        const double end=fmin(1.,fmax(t,fmin(tx,tz)));
        if(end>t||end==1){
            uint16_t weight{};
            const uint32_t crossed=uint32_t(x)+uint32_t(z)*columns;
            // Physical radius may differ within a cached graph or a mixed-size
            // formation. Enter only cells reachable in that actual shared graph.
            if(!map_cell_cost(map,crossed,&weight)||!weight||!in_graph(crossed))return false;
            const spatial::Point point=end==1?to:spatial::Point{from.key,float(double(from.x)+dx*end),float(double(from.z)+dz*end)};
            if(!terrain_sweep(map,radius,previous,point))return false;
            cost+=(end-t)*distance*weight;
            previous=point;t=end;
        }
        if(end==1){*out=cost;return true;}
        const bool horizontal=tx<=tz,vertical=tz<=tx;
        if(horizontal){x+=sx;tx+=step_x;}
        if(vertical){z+=sz;tz+=step_z;}
    }
    return false;
}
// Two perpendicular approaches can be mutually blocked before either reaches
// their common cell center, with no free full-cell retreat behind them. Let
// the higher stable entity yield a *physical* partial step away from the
// lower priority claimant. Use the same old-position sweep and final
// simultaneous conflict resolution; never move any stationary actor.
bool yield_clearance(const Actors *a,uint32_t row,uint32_t blocker,float x,float z,double budget,spatial::Point *out){
    if(blocker>=a->count||!less_entity(a->rows[blocker].entity,a->rows[row].entity)||
       a->rows[blocker].order->state!=MOVE_BLOCKED)return false;
    const auto &p=a->old_positions[row],&other=a->old_positions[blocker];
    const double ax=double(p.x)-other.x,az=double(p.z)-other.z;
    const double vx=double(x)-p.x,vz=double(z)-p.z;
    const double before=ax*ax+az*az;
    const double directions[][2]={{ax,az},{-vx,-vz},{-vz,vx},{vz,-vx},{ax,0},{0,az}};
    // Bounded geometric line-search, used only after both direct progress
    // and full-cell repair failed. Smaller steps are useful beside walls.
    for(unsigned division=1;division<=8;division*=2){
        double best=before;spatial::Point chosen=p;
        for(const auto &direction:directions){
            const double n=length(direction[0],direction[1]);
            if(!(n>0)||direction[0]*ax+direction[1]*az<=0)continue;
            const double step=budget/(division*n);
            const spatial::Point q{row,float(double(p.x)+direction[0]*step),float(double(p.z)+direction[1]*step)};
            const double dx=double(q.x)-other.x,dz=double(q.z)-other.z,gain=dx*dx+dz*dz;
            if(gain>best&&sweep(a,row,p,q)==SWEEP_CLEAR){best=gain;chosen=q;}
        }
        if(best>before){*out=chosen;return true;}
    }
    return false;
}
struct DetourResult { uint32_t goal, waypoint, steps; };
// Per-worker stack scratch, bounded for every map resolution. Initialize
// only the current rectangle; a small search does not pay for the wide one.
constexpr uint32_t detour_side=2*detour_ring_limit+1,detour_cells=detour_side*detour_side;
struct DetourNode { uint32_t cell, first, steps; };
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
    const uint32_t width=x1-x0;
    bool seen[detour_cells];
    memset(seen,0,size_t(width)*(z1-z0)*sizeof(bool));
    DetourNode queue[detour_cells];
    uint32_t head=0,tail=0,unused{};
    const uint32_t target=destination(route,*a->rows[row].order);
    uint64_t initial{};
    const auto initial_status=flow_step_to(route.field,map,cell,target,&unused,&initial);
    if(initial_status!=FlowStatus::step&&initial_status!=FlowStatus::reached)return false;
    auto enqueue=[&](uint32_t next,const spatial::Point &from,uint32_t first,uint32_t steps) {
        const uint32_t x=next%columns,z=next/columns;
        if(x<x0||x>=x1||z<z0||z>=z1)return;
        const uint32_t index=(x-x0)+(z-z0)*width;
        if(seen[index])return;
        uint32_t ignored{};
        const auto status=flow_step_to(route.field,map,next,target,&ignored);
        if(status!=FlowStatus::step&&status!=FlowStatus::reached)return;
        spatial::Point to{row,0,0};
        if(!map_cell_center(map,next,&to.x,&to.z)||sweep(a,row,from,to)!=SWEEP_CLEAR)return;
        seen[index]=true;
        if(first==no_waypoint&&!identical_position(p,to))first=next;
        queue[tail++]={next,first,steps+uint32_t(!identical_position(from,to))}; // each local cell enqueued at most once
    };
    auto adjacent=[&](uint32_t from,const spatial::Point &position,uint32_t first,uint32_t steps) {
        const uint32_t x=from%columns,z=from/columns;
        if(z>z0)enqueue(from-columns,position,first,steps);
        if(x+1<x1)enqueue(from+1,position,first,steps);
        if(z+1<z1)enqueue(from+columns,position,first,steps);
        if(x>x0)enqueue(from-1,position,first,steps);
    };
    // A unit may be between centers when a collision is first encountered.
    // Prefer a direct safe step to an adjacent center; current center remains
    // another valid edge to retreat around a close blocker.
    adjacent(cell,p,no_waypoint,0);
    enqueue(cell,p,no_waypoint,0);
    while(head<tail){
        const auto n=queue[head++];
        uint64_t distance{};
        const auto status=flow_step_to(route.field,map,n.cell,target,&unused,&distance);
        if(n.first!=no_waypoint&&(status==FlowStatus::step||status==FlowStatus::reached)&&
           (desired==no_waypoint?distance<initial:n.cell==desired)){
            *out={n.cell,n.first,n.steps};
            return true;
        }
        spatial::Point center{row,0,0};
        if(!map_cell_center(map,n.cell,&center.x,&center.z))return false;
        adjacent(n.cell,center,n.first,n.steps);
    }
    return false;
}
bool detour(const Actors *a,uint32_t row,const RouteSlot &route,uint32_t cell,uint32_t desired,DetourResult *out) {
    // Pay only for the small neighborhood on ordinary encounters. A deeper
    // stationary formation can require one wider, still strictly bounded repair.
    return detour_search(a,row,route,cell,desired,a->detour_near_ring,out)||
           (a->detour_max_ring>a->detour_near_ring&&
            detour_search(a,row,route,cell,desired,a->detour_max_ring,out));
}
// A direct target is retained once the static LOS has been validated.
// On obstructed routes, string-pull a bounded prefix of the same shared
// tree. Weighted roads remain beneficial: do not replace a cheaper prefix
// or path with a more expensive straight segment just to avoid a turn.
uint32_t route_waypoint(const Actors *a,uint32_t row,const RouteSlot &route,uint32_t cell,uint32_t next,uint32_t target){
    const auto *map=a->world->map;auto &order=*a->rows[row].order;const auto &p=a->old_positions[row];
    const auto uniform=flow_uniform_cost(route.field,map);
    const float radius=a->rows[row].radius;
    const double size=map_cell_size(map),local_range=size*a->detour_max_ring;
    spatial::Point center{row,0,0},goal{row,0,0};
    if(!map_cell_center(map,cell,&center.x,&center.z)||!map_cell_center(map,target,&goal.x,&goal.z))return no_waypoint;
    const double offset=length(double(center.x)-p.x,double(center.z)-p.z)/size;
    uint16_t current_cost{};if(!map_cell_cost(map,cell,&current_cost)||!current_cost)return no_waypoint;
    const double slack=offset*current_cost;
    const double distance=length(double(goal.x)-p.x,double(goal.z)-p.z);
    const bool first=!order.direct_checked;
    order.direct_checked=true;
    if(first||uniform||distance<=local_range){
        double cost{};uint64_t tree_cost{};
        // Near a target also test the physical bodies along its entire
        // approach, not just static geometry. Far-away moving crowds still
        // use the ordinary per-tick exact swept collision and local repairs.
        const bool local=distance<=local_range;
        if(terrain_line_cost(map,route.field,radius,p,goal,uniform,&cost)&&
           (uniform||(flow_path_cost(route.field,map,cell,target,&tree_cost)&&
             cost<=double(tree_cost)+slack+DBL_EPSILON*fmax(1.,cost)))&&
           (!local||sweep_actors(a,row,p,goal)==SWEEP_CLEAR))return target;
    }
    if(cell==target)return target;
    uint32_t best=no_waypoint,candidate=next;
    double route_cost=slack;
    // The local budget is a configured physical search radius, not a path
    // length cap. The rejected long LOS is not repeated on every tick.
    for(uint32_t step=0;step<a->detour_near_ring&&candidate!=cell;++step){
        spatial::Point endpoint{row,0,0};uint16_t weight{};
        if(!map_cell_center(map,candidate,&endpoint.x,&endpoint.z)||!map_cell_cost(map,candidate,&weight)||!weight)break;
        route_cost+=weight;
        double cost{};
        if(terrain_line_cost(map,route.field,radius,p,endpoint,uniform,&cost)&&
           cost<=route_cost+DBL_EPSILON*fmax(1.,cost)&&sweep_actors(a,row,p,endpoint)==SWEEP_CLEAR)best=candidate;
        if(candidate==target)break;
        uint32_t after{};
        if(flow_step_to(route.field,map,candidate,target,&after)!=FlowStatus::step||after==candidate)break;
        candidate=after;
    }
    if(best!=no_waypoint)return best;
    // Off-centre positions may approach their real next waypoint directly if
    // safe; only retreat to the cell centre when the next edge is blocked.
    if(!identical_position(p,center)){
        spatial::Point endpoint{row,0,0};
        if(!map_cell_center(map,next,&endpoint.x,&endpoint.z)||sweep(a,row,p,endpoint)!=SWEEP_CLEAR)return cell;
    }
    return next;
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
        // An ownership change invalidates the previously authorized route
        // before any motion, even if the command dispatcher has not run yet.
        if(!row.alive||(row.owner != row.order->authorized_owner)||
           !ecs::ecs_has(a->world->ecs,row.order->authorized_owner,a->world->player)){
            a->states[i]=MOVE_STALE;continue;
        }
        const auto *route = route_slot(a, row.order->route);
        if (!route) { a->states[i] = MOVE_STALE; continue; }
        if (!route->valid) { a->states[i] = MOVE_NO_PATH; continue; }
        uint32_t cell{}, next{};
        if (!map_world_to_cell(a->world->map, p.x, p.z, &cell)) { a->states[i] = MOVE_NO_PATH; continue; }
        const uint32_t target=destination(*route,*row.order);
        const auto flow = flow_step_to(route->field,a->world->map,cell,target,&next);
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
                    row.order->detour_goal=no_waypoint;row.order->detour_steps=0;
                    a->states[i]=MOVE_BLOCKED;
                    continue;
                }
                row.order->detour_goal=repair.goal;row.order->detour_steps=repair.steps;
                waypoint=repair.waypoint;
            }else{
                waypoint=route_waypoint(a,i,*route,cell,next,target);
                if(waypoint==no_waypoint){a->states[i]=MOVE_STALE;continue;}
            }
            row.order->waypoint=waypoint;
        }
        if(!map_cell_center(a->world->map,waypoint,&x,&z)){a->states[i]=MOVE_STALE;continue;}
        const double budget=double(row.speed)*ctx.dt;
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
            if(row.order->detour_goal!=no_waypoint){
                if(row.order->detour_steps)--row.order->detour_steps;
                if(waypoint==row.order->detour_goal){row.order->detour_goal=no_waypoint;row.order->detour_steps=0;}
            }
            a->states[i]=waypoint==target?MOVE_ARRIVED:MOVE_TRAVELLING;
            continue;
        }
        advance();
        if(identical_position(p,proposal)){a->states[i]=MOVE_BLOCKED;continue;}
        uint32_t blocking=UINT32_MAX;
        auto status=sweep(a,i,p,proposal,&blocking);
        if(status==SWEEP_TERRAIN||status==SWEEP_STATIONARY||
           (status==SWEEP_OTHER&&row.order->destination!=no_waypoint&&row.order->state==MOVE_BLOCKED)){
            DetourResult repair{};
            // A formation unit blocked by moving traffic on the previous
            // tick also tries local geometric repair around the old-position
            // snapshot. Swept checks still include every actor and the final
            // conflict resolver still verifies simultaneous proposals. Other
            // orders retain conservative single-target behavior.
            if((row.order->detour_goal==no_waypoint&&waypoint==target&&detour(a,i,*route,cell,target,&repair))||
               detour(a,i,*route,cell,row.order->detour_goal,&repair)||
               (row.order->detour_goal!=no_waypoint&&detour(a,i,*route,cell,no_waypoint,&repair))){
                row.order->detour_goal=repair.goal;row.order->detour_steps=repair.steps;
                row.order->waypoint=waypoint=repair.waypoint;
                if(!map_cell_center(a->world->map,waypoint,&x,&z)){a->states[i]=MOVE_STALE;continue;}
                advance();
                status=identical_position(p,proposal)?SWEEP_OTHER:sweep(a,i,p,proposal,&blocking);
            }
        }
        if(status==SWEEP_OTHER&&row.order->destination!=no_waypoint&&row.order->state==MOVE_BLOCKED&&
           yield_clearance(a,i,blocking,x,z,budget,&proposal)){
            row.order->waypoint=no_waypoint;row.order->detour_goal=no_waypoint;row.order->detour_steps=0;
            a->states[i]=MOVE_TRAVELLING;a->accepted[i]=proposal_valid;continue;
        }
        if(status!=SWEEP_CLEAR){proposal=p;a->states[i]=MOVE_BLOCKED;continue;}
        const bool reached = proposal.x == x && proposal.z == z;
        a->states[i] = reached && waypoint == target ? MOVE_ARRIVED : MOVE_TRAVELLING;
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
        route.valid = rebuild_route(a,route,a->world->map,true);
        route.revision = revision;
    }
    // One dense pass even when many fields were rebuilt; no route × actors scan.
    for (uint32_t j = 0; j < a->count; ++j)
        if (auto *route = route_slot(a, a->rows[j].order->route); route && route->replanned)
            { a->rows[j].order->waypoint = no_waypoint;
              a->rows[j].order->detour_goal = no_waypoint;a->rows[j].order->detour_steps=0;a->rows[j].order->direct_checked=false; }
    return true;
}
bool reserve_formation(Actors *a,uint32_t count){
    if(count<=a->formation_capacity)return true;
    uint32_t cap=a->formation_capacity?a->formation_capacity:1;
    while(cap<count){
        if(cap>a->config.max_actors/2){cap=a->config.max_actors;break;}
        cap*=2;
    }
    constexpr size_t stride=sizeof(FormationMember)+sizeof(FormationCell);
    static_assert(alignof(FormationMember)>=alignof(FormationCell));
    const size_t growth=size_t(cap-a->formation_capacity);
    if(size_t(cap)>SIZE_MAX/stride||growth>(SIZE_MAX-a->stats.scratch_bytes)/stride)return false;
    auto *members=static_cast<FormationMember *>(malloc(size_t(cap)*stride));
    if(!members)return false;
    free(a->formation_members);
    a->formation_members=members;
    a->formation_cells=reinterpret_cast<FormationCell *>(members+cap);
    a->stats.scratch_bytes+=growth*stride;a->formation_capacity=cap;
    return true;
}
int entity_compare(const void *p,const void *q){
    const auto a=*static_cast<const ecs::EcsEntity *>(p),b=*static_cast<const ecs::EcsEntity *>(q);
    return less_entity(a,b)?-1:less_entity(b,a)?1:0;
}
bool selected(const Actors *a,uint32_t count,ecs::EcsEntity e){
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(less_entity(a->spawned[mid],e))lo=mid+1;else hi=mid;}
    return lo<count&&(a->spawned[lo] == e);
}
int member_compare(const void *p,const void *q){
    const auto &a=*static_cast<const FormationMember *>(p),&b=*static_cast<const FormationMember *>(q);
    if(a.distance!=b.distance)return a.distance<b.distance?-1:1;
    if(a.lateral!=b.lateral)return a.lateral<b.lateral?-1:1;
    return entity_compare(&a.entity,&b.entity);
}
int slot_compare(const void *p,const void *q){
    const auto &a=*static_cast<const FormationCell *>(p),&b=*static_cast<const FormationCell *>(q);
    if(a.forward!=b.forward)return a.forward>b.forward?-1:1;
    if(a.lateral!=b.lateral)return a.lateral<b.lateral?-1:1;
    return a.cell<b.cell?-1:a.cell>b.cell?1:0;
}
// Only blocked player clicks need a cold connectivity probe. One temporary
// bounded field from a selected member finds the nearest statically clear
// reachable cell, rather than trying an unbounded sequence of full routes.
ActorStatus nearest_anchor(Actors *a,ecs::EcsEntity member,float x,float z,float radius,uint32_t *goal){
    const auto *map=a->world->map;
    float px{},pz{};
    if(map_cell_center(map,*goal,&px,&pz)&&map_footprint_clear(map,px,pz,2*radius,2*radius))return ACTORS_OK;
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,member,a->world->scene.local));
    uint32_t source{};
    if(!t||!map_world_to_cell(map,t->translation.x,t->translation.z,&source))return ACTORS_NO_PATH;
    auto *probe=flow_create(map_cell_count(map),a->config.max_flow_bytes);
    if(!probe)return ACTORS_LIMIT;
    if(!flow_build(probe,map,source,radius)){flow_destroy(probe);return ACTORS_NO_PATH;}
    uint32_t best=no_waypoint;double best_distance=INFINITY;
    for(uint32_t cell=0;cell<map_cell_count(map);++cell){
        uint32_t ignored{};
        if(!map_cell_center(map,cell,&px,&pz))continue;
        const double dx=double(px)-x,dz=double(pz)-z,d=dx*dx+dz*dz;
        if(d>=best_distance)continue;
        const auto status=flow_next(probe,map,cell,&ignored);
        if((status!=FlowStatus::step&&status!=FlowStatus::reached)||
           !map_footprint_clear(map,px,pz,2*radius,2*radius))continue;
        best=cell;best_distance=d;
    }
    flow_destroy(probe);
    if(best==no_waypoint)return ACTORS_NO_PATH;
    *goal=best;return ACTORS_OK;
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
int point_key_compare(const void *p,const void *q){
    const auto a=static_cast<const spatial::Point *>(p)->key,b=static_cast<const spatial::Point *>(q)->key;
    return a<b?-1:a>b?1:0;
}
bool reserved(const Actors *a,uint32_t claims,uint32_t cell){
    uint32_t lo=0,hi=claims;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a->proposed[mid].key<cell)lo=mid+1;else hi=mid;}
    return lo<claims&&a->proposed[lo].key==cell;
}
struct FormationVisit {const Actors *a;uint32_t count;float x,z,radius;};
bool formation_clear(const spatial::Point *point,void *opaque){
    const auto &q=*static_cast<const FormationVisit *>(opaque);
    const auto &row=q.a->rows[point->key];
    // Snapshot stores full generational identity; fail closed if an external
    // caller broke the batch contract by despawning an indexed actor.
    if(q.a->access_ready&&!ecs::ecs_alive(q.a->world->ecs,row.entity))return false;
    if(selected(q.a,q.count,row.entity))return true;
    const double dx=double(point->x)-q.x,dz=double(point->z)-q.z;
    const double r=double(q.radius)+row.radius;
    return dx*dx+dz*dz>=r*r;
}
bool prepare_access_snapshot(Actors *a){
    if(a->access_ready)return true;
    const uint32_t cells=map_cell_count(a->world->map);
    if(!a->access_claims){
        if(size_t(cells)>(SIZE_MAX-a->stats.scratch_bytes)/sizeof(uint32_t))return false;
        a->access_claims=static_cast<uint32_t *>(calloc(cells,sizeof(uint32_t)));
        if(!a->access_claims)return false;
        a->stats.scratch_bytes+=size_t(cells)*sizeof(uint32_t);
    }else for(uint32_t i=0;i<cells;++i)a->access_claims[i]=0;
    bump(a->stats.access_snapshot_builds);
    if(!detail::collect(a))return false;
    bool valid=detail::rebuild(a,a->old_positions,a->count);
    for(uint32_t i=0;i<a->count;++i){
        auto &row=a->rows[i];
        if(valid)if(const auto *route=route_slot(a,row.order->route)){
            const uint32_t cell=destination(*route,*row.order);
            if(cell>=cells||a->access_claims[cell]==UINT32_MAX)valid=false;
            else ++a->access_claims[cell];
        }
        // Repurpose the existing movement scratch: only copied entity, radius,
        // and old_positions remain usable in the command phase. No extra O(N)
        // buffer and no borrowed column can survive a task insert/remove.
        row.order=nullptr;row.transform=nullptr;
    }
    a->access_ready=valid;return valid;
}
uint32_t actor_reserved_cell(Actors *a,ecs::EcsEntity actor){
    const auto *order=static_cast<const MoveOrder *>(ecs::ecs_get_const(a->world->ecs,actor,a->world->movement));
    if(order)if(const auto *route=route_slot(a,order->route))return destination(*route,*order);
    return no_waypoint;
}
void release_access_claim(Actors *a,uint32_t cell){
    if(!a->access_ready||cell==no_waypoint)return;
    if(cell>=map_cell_count(a->world->map)||!a->access_claims[cell])a->access_ready=false;
    else --a->access_claims[cell];
}
// Check reservations on neighboring cells too when large actors need
// separation beyond one cell. The largest live radius is conservative for
// mixed-size groups; actual occupancy below uses exact pair radii.
bool access_claim_clear(const Actors *a,uint32_t cell,uint32_t own,float radius){
    const auto *map=a->world->map;
    const uint32_t cols=map_columns(map),rows=map_rows(map),cx=cell%cols,cz=cell/cols;
    const double r=double(radius)+a->max_radius,size=map_cell_size(map);
    const double extent=ceil(r/size);
    const uint32_t x0=uint32_t(fmax(0.,double(cx)-extent)),z0=uint32_t(fmax(0.,double(cz)-extent));
    const uint32_t x1=uint32_t(fmin(double(cols-1),double(cx)+extent)),z1=uint32_t(fmin(double(rows-1),double(cz)+extent));
    for(uint32_t z=z0;z<=z1;++z)for(uint32_t x=x0;x<=x1;++x){
        const uint32_t other=x+z*cols;
        if(a->access_claims[other]<=(other==own?1u:0u))continue;
        const double dx=(double(x)-cx)*size,dz=(double(z)-cz)*size;
        if(dx*dx+dz*dz<r*r)return false;
    }
    return true;
}
template<typename Visit> void access_cells(const TerrainMap *map,float x,float z,double low,double high,Visit visit){
    const auto cols=map_columns(map),rows=map_rows(map);
    const double size=map_cell_size(map),cx=double(x)/size+cols*.5,cz=double(z)/size+rows*.5;
    const double extent=high/size;
    if(cx+extent<0||cz+extent<0||cx-extent>=cols||cz-extent>=rows)return;
    const uint32_t x0=uint32_t(fmax(0.,floor(cx-extent))),z0=uint32_t(fmax(0.,floor(cz-extent)));
    const uint32_t x1=uint32_t(fmin(double(cols-1),floor(cx+extent))),z1=uint32_t(fmin(double(rows-1),floor(cz+extent)));
    for(uint32_t iz=z0;iz<=z1;++iz)for(uint32_t ix=x0;ix<=x1;++ix){
        const uint32_t cell=ix+iz*cols;float px{},pz{};
        if(!map_cell_center(map,cell,&px,&pz))continue;
        const double dx=double(px)-x,dz=double(pz)-z,d=dx*dx+dz*dz;
        if(d>=low*low&&d<=high*high)visit(cell,px,pz,d);
    }
}
ActorStatus access_order(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,bool leave,
                         float avoid_x=0,float avoid_z=0,float avoid_range=0,AccessPredicate filter=nullptr,void *context=nullptr){
    float radius{};
    if(!a||!isfinite(x)||!isfinite(z)||!isfinite(range)||!(range>0)||!isfinite(avoid_range)||avoid_range<0||
       (avoid_range>0&&(!isfinite(avoid_x)||!isfinite(avoid_z)))||!ecs::ecs_has(a->world->ecs,owner,a->world->player)||!owns(*a->world,owner,actor,&radius))return ACTORS_INVALID;
    const auto *map=a->world->map;
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,actor,a->world->scene.local));
    uint32_t current{};
    if(!t||!map_world_to_cell(map,t->translation.x,t->translation.z,&current))return ACTORS_NO_PATH;
    const float ox=t->translation.x,oz=t->translation.z;
    const double low=leave?double(range)+radius:0.,high=leave?low+a->egress_metres:range;
    uint32_t anchor=no_waypoint;double nearest=INFINITY;
    // Both arrival and egress share the authored access anchor. Egress
    // reverses the shared tree toward an outside slot, not one map per worker.
    access_cells(map,x,z,0,range,[&](uint32_t cell,float px,float pz,double d){
        if(d<nearest&&map_footprint_clear(map,px,pz,2*radius,2*radius)){anchor=cell;nearest=d;}
    });
    if(anchor==no_waypoint){if(!leave)return ACTORS_NO_PATH;anchor=current;}
    if(!prepare_access_snapshot(a))return ACTORS_LIMIT;
    a->spawned[0]=actor;
    RouteHandle handle{};RouteSlot stage{};RouteSlot *route{};
    auto fail=[&](ActorStatus status){flow_destroy(stage.field);return status;};
    auto acquired=acquire_selected_route(a,anchor,radius,1,&handle,&stage,&route);
    if(acquired!=ACTORS_OK)return fail(acquired);
    uint32_t ignored{};
    const auto reachable=flow_next(route->field,map,current,&ignored);
    if(reachable==FlowStatus::unreachable&&anchor!=current){
        // If the nearest access anchor is on the other side of a wall,
        // root the same tree at the worker instead and search the authored
        // circle for a reachable alternative. No per-candidate flow rebuild.
        flow_destroy(stage.field);stage={};anchor=current;route=nullptr;
        acquired=acquire_selected_route(a,anchor,radius,1,&handle,&stage,&route);
        if(acquired!=ACTORS_OK)return fail(acquired);
    }else if(reachable!=FlowStatus::step&&reachable!=FlowStatus::reached)return fail(ACTORS_NO_PATH);
    // Prepare the existing parent tree once, so every candidate can use a
    // true path cost instead of Euclidean proximity to the worker. Direct
    // legal approaches may be shorter than the common-ancestor path.
    if(!flow_prepare_tree(route->field,map))return fail(ACTORS_INVALID);
    route->tree=true;
    const auto uniform=flow_uniform_cost(route->field,map);
    const double cell_size=map_cell_size(map);
    float center_x{},center_z{};uint16_t cell_cost{};
    if(!map_cell_center(map,current,&center_x,&center_z)||!map_cell_cost(map,current,&cell_cost)||!cell_cost)return fail(ACTORS_NO_PATH);
    const double start_cost=length(double(ox)-center_x,double(oz)-center_z)/cell_size*cell_cost;
    const spatial::Point origin{0,ox,oz};
    const uint32_t own=actor_reserved_cell(a,actor);
    bool legal=false;uint32_t best=no_waypoint;double cost=INFINITY,tie=INFINITY;
    access_cells(map,x,z,low,high,[&](uint32_t cell,float px,float pz,double target_distance){
        const auto status=flow_next(route->field,map,cell,&ignored);
        if((status!=FlowStatus::step&&status!=FlowStatus::reached)||!map_footprint_clear(map,px,pz,2*radius,2*radius)||
           (filter&&!filter(context,px,pz)))return;
        // A queue cell near the destination must not be a worker's current
        // previous-access cell, even when both circles are closely spaced.
        if(leave&&avoid_range>0&&hypot(double(px)-avoid_x,double(pz)-avoid_z)<double(avoid_range)+radius)return;
        legal=true;
        const double distance=length(double(px)-ox,double(pz)-oz)/cell_size;
        // A straight lower bound cannot beat the selected weighted cost.
        if(distance>cost||!access_claim_clear(a,cell,own,radius))return;
        FormationVisit visit{a,1,px,pz,radius};
        const auto result=spatial::grid_visit_radius(a->grid,px,pz,
            detail::conservative_radius(double(radius)+a->max_radius),formation_clear,&visit);
        if(result.status!=spatial::SPATIAL_OK||result.stopped)return;
        uint64_t tree_cost{};
        if(!flow_path_cost(route->field,map,current,cell,&tree_cost))return;
        double rank=double(tree_cost)+start_cost,direct{};
        const spatial::Point endpoint{0,px,pz};
        if(terrain_line_cost(map,route->field,radius,origin,endpoint,uniform,&direct))rank=fmin(rank,direct);
        const double secondary=target_distance;
        if(rank<cost||(rank==cost&&secondary<tie)){best=cell;cost=rank;tie=secondary;}
    });
    if(best==no_waypoint)return fail(legal?ACTORS_OCCUPIED:ACTORS_NO_PATH);
    release_access_claim(a,own);
    commit_selected_route(a,handle,stage);
    const MoveOrder order{handle,no_waypoint,MOVE_TRAVELLING,no_waypoint,best,0,owner};
    if(ecs::ecs_set(a->world->ecs,actor,a->world->movement,&order)!=ecs::ECS_OK){a->access_ready=false;return ACTORS_INVALID;}
    if(a->access_ready)++a->access_claims[best];
    return ACTORS_OK;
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
    const MoveOrder order{route,no_waypoint,MOVE_TRAVELLING,no_waypoint,no_waypoint,0,owner};
    for (uint32_t i = 0; i < count; ++i)
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK)
            return ACTORS_INVALID;
    a->access_ready=false;
    return ACTORS_OK;
}
ActorStatus actors_move_formation(Actors *a,ecs::EcsEntity owner,const ecs::EcsEntity *units,uint32_t count,float x,float z){
    if(!a||!units||!count||count>a->config.max_actors||!ecs::ecs_has(a->world->ecs,owner,a->world->player))
        return ACTORS_INVALID;
    const auto *map=a->world->map;
    uint32_t goal{};
    if(!map_world_to_cell(map,x,z,&goal))return ACTORS_NO_PATH;
    // Validate every member before touching any existing order. Copy to the
    // existing cold spawn scratch so selection enumeration is deterministic
    // and duplicate entity handles can never create extra slot reservations.
    float radius=0;double sum_x=0,sum_z=0;
    for(uint32_t i=0;i<count;++i){
        float r{};
        if(!owns(*a->world,owner,units[i],&r))return ACTORS_INVALID;
        const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,units[i],a->world->scene.local));
        if(!t||!isfinite(t->translation.x)||!isfinite(t->translation.z)||!isfinite(r)||!(r>0))return ACTORS_INVALID;
        sum_x+=t->translation.x;sum_z+=t->translation.z;radius=fmaxf(radius,r);
        a->spawned[i]=units[i];
    }
    qsort(a->spawned,count,sizeof(*a->spawned),entity_compare);
    for(uint32_t i=1;i<count;++i)if((a->spawned[i-1] == a->spawned[i]))return ACTORS_INVALID;
    if(!reserve_formation(a,count))return ACTORS_LIMIT;
    const auto anchor=nearest_anchor(a,a->spawned[0],x,z,radius,&goal);
    if(anchor!=ACTORS_OK)return anchor;
    RouteHandle handle{};RouteSlot staged{};RouteSlot *route{};
    const auto acquired=acquire_selected_route(a,goal,radius,count,&handle,&staged,&route);
    auto fail=[&](ActorStatus status){flow_destroy(staged.field);return status;};
    if(acquired!=ACTORS_OK)return fail(acquired);
    double forward_x=double(x)-sum_x/count,forward_z=double(z)-sum_z/count;
    if(!forward_x&&!forward_z)forward_x=1; // stable world-axis tie when already centered
    for(uint32_t i=0;i<count;++i){
        const auto entity=a->spawned[i];
        const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,entity,a->world->scene.local));
        uint32_t current{},ignored{};uint64_t cost{};
        if(!t||!map_world_to_cell(map,t->translation.x,t->translation.z,&current))return fail(ACTORS_NO_PATH);
        const auto status=flow_next(route->field,map,current,&ignored,&cost);
        if(status!=FlowStatus::step&&status!=FlowStatus::reached)return fail(ACTORS_NO_PATH);
        a->formation_members[i]={entity,cost,-forward_z*t->translation.x+forward_x*t->translation.z};
    }
    // A formation rebuild may reorder the shared scratch even on failure.
    // Invalidate any earlier access snapshot before touching those buffers.
    a->access_ready=false;
    if(!detail::collect(a)||!detail::rebuild(a,a->old_positions,a->count))return fail(ACTORS_INVALID);
    // Preserve others' pending targets (including exact-point logistics
    // access) without a second grid allocation. Reuse proposal keys during
    // this owner-thread command as sorted cell reservations.
    uint32_t claims=0;
    for(uint32_t i=0;i<a->count;++i){
        const auto &row=a->rows[i];
        if(selected(a,count,row.entity))continue;
        if(const auto *other=route_slot(a,row.order->route))
            a->proposed[claims++]={destination(*other,*row.order),0,0};
    }
    qsort(a->proposed,claims,sizeof(*a->proposed),point_key_compare);
    const auto cols=map_columns(map),rows=map_rows(map),cx=goal%cols,cz=goal/cols;
    const double interval=ceil(2.*radius/map_cell_size(map));
    if(!isfinite(interval)||interval<1||interval>fmax(double(cols),double(rows)))return fail(ACTORS_OCCUPIED);
    const uint32_t spacing=uint32_t(interval);
    const auto maximum_x=cx>cols-1-cx?cx:cols-1-cx;
    const auto maximum_z=cz>rows-1-cz?cz:rows-1-cz;
    const int64_t max_ring=(maximum_x>maximum_z?maximum_x:maximum_z)/spacing;
    uint32_t found=0;
    auto candidate=[&](int64_t dx,int64_t dz){
        if(found==count)return;
        const int64_t ix=int64_t(cx)+dx*spacing,iz=int64_t(cz)+dz*spacing;
        if(ix<0||iz<0||ix>=cols||iz>=rows)return;
        const uint32_t cell=uint32_t(ix)+uint32_t(iz)*cols;
        uint32_t ignored{};
        const auto status=flow_next(route->field,map,cell,&ignored);
        if((status!=FlowStatus::step&&status!=FlowStatus::reached)||reserved(a,claims,cell))return;
        float px{},pz{};
        if(!map_cell_center(map,cell,&px,&pz)||!map_footprint_clear(map,px,pz,2*radius,2*radius))return;
        FormationVisit visit{a,count,px,pz,radius};
        const auto result=spatial::grid_visit_radius(a->grid,px,pz,
            detail::conservative_radius(double(radius)+a->max_radius),formation_clear,&visit);
        if(result.status!=spatial::SPATIAL_OK||result.stopped)return;
        a->formation_cells[found++]={cell,forward_x*px+forward_z*pz,-forward_z*px+forward_x*pz};
    };
    candidate(0,0);
    // Nearest Chebyshev rings, one perimeter visit per candidate lattice
    // cell. The spacing derives from largest member diameter; no fixed unit
    // count/formation radius and no per-actor whole-map search.
    for(int64_t r=1;r<=max_ring&&found<count;++r){
        for(int64_t dx=-r;dx<=r&&found<count;++dx){candidate(dx,-r);candidate(dx,r);}
        for(int64_t dz=-r+1;dz<r&&found<count;++dz){candidate(-r,dz);candidate(r,dz);}
    }
    if(found!=count)return fail(ACTORS_OCCUPIED);
    bool needs_tree=false;
    for(uint32_t i=0;i<count;++i)needs_tree|=a->formation_cells[i].cell!=goal;
    if(needs_tree){
        if(!flow_prepare_tree(route->field,map))return fail(ACTORS_INVALID);
        route->tree=true;
    }
    // Leading members fill the furthest side first, reducing the chance
    // that an early arrival parks at the entrance of a shared bottleneck.
    qsort(a->formation_members,count,sizeof(*a->formation_members),member_compare);
    qsort(a->formation_cells,count,sizeof(*a->formation_cells),slot_compare);
    commit_selected_route(a,handle,staged);
    // All entity membership, reachability and capacities are now checked;
    // non-structural ecs_set cannot fail for these validated live members.
    for(uint32_t i=0;i<count;++i){
        const MoveOrder order{handle,no_waypoint,MOVE_TRAVELLING,no_waypoint,a->formation_cells[i].cell,0,owner};
        if(ecs::ecs_set(a->world->ecs,a->formation_members[i].entity,a->world->movement,&order)!=ecs::ECS_OK)
            return fail(ACTORS_INVALID);
    }
    a->access_ready=false;
    return ACTORS_OK;
}
bool actors_access_begin(Actors *a){
    if(!a||a->access_batch)return false;
    a->access_batch=true;a->access_ready=false;return true;
}
void actors_access_end(Actors *a){if(a){a->access_ready=false;a->access_batch=false;}}
ActorStatus actors_move_access(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range){
    if(!a)return ACTORS_INVALID;
    const bool temporary=!a->access_batch;
    if(temporary&&!actors_access_begin(a))return ACTORS_INVALID;
    const auto result=access_order(a,owner,actor,x,z,range,false);
    if(temporary)actors_access_end(a);
    return result;
}
ActorStatus actors_move_access_filtered(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,
                                       AccessPredicate filter,void *context){
    if(!a||!filter)return ACTORS_INVALID;
    const bool temporary=!a->access_batch;
    if(temporary&&!actors_access_begin(a))return ACTORS_INVALID;
    const auto result=access_order(a,owner,actor,x,z,range,false,0,0,0,filter,context);
    if(temporary)actors_access_end(a);
    return result;
}
ActorStatus actors_retry_access(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                float x,float z,float range,AccessRetryHistory *history){
    if(!a||!history||history->count>access_failed_slot_limit)return ACTORS_INVALID;
    const auto *map=a->world->map;const auto revision=map_revision(map);
    if(history->revision!=revision){*history={};history->revision=revision;}
    const uint32_t failed=actor_reserved_cell(a,actor);
    if(failed<map_cell_count(map)){
        bool present=false;
        for(uint32_t i=0;i<history->count;++i)present|=history->slots[i]==failed;
        if(!present){
            if(history->count==access_failed_slot_limit)return ACTORS_NO_PATH;
            history->slots[history->count++]=failed;
        }
    }
    struct Filter {const TerrainMap *map;const AccessRetryHistory *history;};
    Filter filter{map,history};
    auto available=[](void *opaque,float px,float pz){
        const auto &f=*static_cast<const Filter *>(opaque);uint32_t cell{};
        if(!map_world_to_cell(f.map,px,pz,&cell))return false;
        for(uint32_t i=0;i<f.history->count;++i)if(f.history->slots[i]==cell)return false;
        return true;
    };
    return actors_move_access_filtered(a,owner,actor,x,z,range,available,&filter);
}
bool actors_access_target_available(Actors *a,ecs::EcsEntity actor,float x,float z,float range){
    if(!a||!isfinite(x)||!isfinite(z)||!isfinite(range)||!(range>0))return false;
    const auto owner=world_owner(*a->world,actor);
    float radius{};if(!owner.generation||!owns(*a->world,owner,actor,&radius))return false;
    const bool temporary=!a->access_batch;if(temporary&&!actors_access_begin(a))return false;
    auto done=[&](bool result){if(temporary)actors_access_end(a);return result;};
    const uint32_t cell=actor_reserved_cell(a,actor);float px{},pz{};
    const auto *map=a->world->map;
    if(!map_cell_center(map,cell,&px,&pz)||!map_footprint_clear(map,px,pz,2*radius,2*radius)||
       hypot(double(px)-x,double(pz)-z)>range||!prepare_access_snapshot(a)||!access_claim_clear(a,cell,cell,radius))return done(false);
    a->spawned[0]=actor;FormationVisit visit{a,1,px,pz,radius};
    const auto hit=spatial::grid_visit_radius(a->grid,px,pz,
        detail::conservative_radius(double(radius)+a->max_radius),formation_clear,&visit);
    return done(hit.status==spatial::SPATIAL_OK&&!hit.stopped);
}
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
    RouteProgress p{};
    bool improved=false;
    if(actors_route_progress(a,actor,&p)){
        const auto *motion=world_motion(*a->world,actor);if(!motion)return true;
        const auto speed=motion->speed;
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
ActorStatus actors_leave_access(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,
                                float avoid_x,float avoid_z,float avoid_range){
    if(!a)return ACTORS_INVALID;
    const bool temporary=!a->access_batch;
    if(temporary&&!actors_access_begin(a))return ACTORS_INVALID;
    const auto result=access_order(a,owner,actor,x,z,range,true,avoid_x,avoid_z,avoid_range);
    if(temporary)actors_access_end(a);
    return result;
}
ActorStatus actors_stop(Actors *a, ecs::EcsEntity owner, const ecs::EcsEntity *units, uint32_t count) {
    if (!a || !units || !count || count>a->config.max_actors ||
        !ecs::ecs_has(a->world->ecs, owner, a->world->player)) return ACTORS_INVALID;
    for (uint32_t i = 0; i < count; ++i) if (!owns(*a->world, owner, units[i], nullptr,true)) return ACTORS_INVALID;
    const MoveOrder order{};
    for (uint32_t i = 0; i < count; ++i){
        if(a->access_ready)release_access_claim(a,actor_reserved_cell(a,units[i]));
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK){a->access_ready=false;return ACTORS_INVALID;}
    }
    return ACTORS_OK;
}
bool actors_tick(Actors *a, float dt, jobs::JobPool *pool) {
    if (!a || a->access_batch || !isfinite(dt) || dt <= 0 || !ecs::ecs_lock_structure(a->world->ecs)) return false;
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
                    if(row.order->detour_goal!=no_waypoint){
                        if(row.order->detour_steps)--row.order->detour_steps;
                        if(row.order->waypoint==row.order->detour_goal){row.order->detour_goal=no_waypoint;row.order->detour_steps=0;}
                    }
                    row.order->waypoint = no_waypoint;
                }
            }
            row.order->state = a->states[i];
            switch (row.order->state) {
            case MOVE_TRAVELLING: ++stats.travelling; break;
            case MOVE_BLOCKED: ++stats.blocked; break;
            case MOVE_NO_PATH: ++stats.unreachable; break;
            case MOVE_ARRIVED: ++stats.arrived; row.order->route = {}; row.order->waypoint=no_waypoint; row.order->detour_goal=no_waypoint; row.order->destination=no_waypoint; break;
            case MOVE_STALE: row.order->route = {}; row.order->waypoint=no_waypoint; row.order->detour_goal=no_waypoint; row.order->destination=no_waypoint; break;
            case MOVE_IDLE: break;
            }
        }
    }
    ecs::ecs_unlock_structure(a->world->ecs);
    return ok;
}
} // namespace veingine::examples::veinbash
