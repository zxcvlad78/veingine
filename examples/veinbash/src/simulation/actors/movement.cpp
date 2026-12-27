#include "simulation/actors/mobility.hpp"
#include "simulation/actors/movement_detail.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/jobs/dispatch.hpp"
#include <math.h>
#include <float.h>
#include <stdint.h>
#include <string.h>

namespace veingine::examples::veinbash {
using detail::no_waypoint;
using detail::length;
using detail::route_slot;
using detail::destination;
using detail::terrain_line_cost;
using detail::update_routes;
namespace {
// Scratch flag bits, not gameplay state. A successful proposal carries whether
// it landed exactly on its current waypoint into the publication phase.
constexpr uint8_t proposal_valid = 1, proposal_reached_waypoint = 2;
// Both zero-distance and accepted moves finish the same waypoint once.
inline void reached_waypoint(MoveOrder &order,uint32_t waypoint){
    if(order.detour_goal!=no_waypoint){
        if(order.detour_steps)--order.detour_steps;
        if(waypoint==order.detour_goal){order.detour_goal=no_waypoint;order.detour_steps=0;}
    }
    order.waypoint=no_waypoint;
}
// Squared minimal distance of two points moving linearly over the same tick.
// A stationary other actor is represented by b==b_end.
bool paths_overlap(const spatial::Point &a, const spatial::Point &a_end,
                   const spatial::Point &b, const spatial::Point &b_end, double radius) {
    const double x = double(a.x) - b.x, z = double(a.z) - b.z;
    const double vx = (double(a_end.x) - a.x) - (double(b_end.x) - b.x);
    const double vz = (double(a_end.z) - a.z) - (double(b_end.z) - b.z);
    const double speed2 = vx * vx + vz * vz;
    return detail::relative_paths_overlap(x,z,vx,vz,speed2,radius);
}
bool identical_position(const spatial::Point &a, const spatial::Point &b) { return a.x == b.x && a.z == b.z; }
struct Visit { const Actors *a; uint32_t row; };
bool nonconflicting(const spatial::Point *other, void *opaque) {
    const auto &v = *static_cast<const Visit *>(opaque);
    const uint32_t j = uint32_t(other->key), i = v.row;
    if (i == j) return true;
    if (v.a->rows[j].priority>=v.a->rows[i].priority) return true;
    const auto &b = v.a->old_positions[j];
    const auto &b_end = v.a->proposed[j];
    return !paths_overlap(v.a->old_positions[i], v.a->proposed[i], b, b_end,
                          double(v.a->rows[i].radius) + v.a->rows[j].radius);
}
enum SweepStatus { SWEEP_CLEAR, SWEEP_TERRAIN, SWEEP_STATIONARY, SWEEP_OTHER };
struct StationaryVisit {
    const Actors *a;
    const spatial::Point *from;
    double vx,vz,speed2;
    uint32_t row;
    bool select_blocker{},stationary{};
    uint32_t blocker{UINT32_MAX};
};
bool overlaps_old_body(const StationaryVisit &v,uint32_t j){
    if(j==v.row)return false;
    const auto &b=v.a->old_positions[j];
    return detail::relative_paths_overlap(double(v.from->x)-b.x,double(v.from->z)-b.z,
         v.vx,v.vz,v.speed2,double(v.a->rows[v.row].radius)+v.a->rows[j].radius);
}
bool clear_stationary_sweep(const spatial::Point *other,void *opaque) {
    auto &v=*static_cast<StationaryVisit *>(opaque);
    const uint32_t j=uint32_t(other->key);
    if(!overlaps_old_body(v,j))return true;
    // A yes/no clearance query needs only the first exact obstruction.
    if(!v.select_blocker){v.blocker=j;return false;}
    // Route handle is immutable during parallel planning. Do not read another
    // actor's concurrently updated waypoint/detour state.
    const bool stationary=!v.a->rows[j].order->route.generation;
    // Query insertion order is a local cache detail. Select stationary
    // blockers first, then the lowest authoritative arbitration key.
    if(v.blocker==UINT32_MAX||(stationary&&!v.stationary)||
       (stationary==v.stationary&&v.a->rows[j].priority<v.a->rows[v.blocker].priority)){
        v.stationary=stationary;v.blocker=j;
    }
    return true;
}
bool terrain_sweep(const TerrainMap *map,float radius,const spatial::Point &from,const spatial::Point &to){
    // World positions and radius originate as binary32; binary64 endpoint
    // bounds avoid rounding up a width and accidentally rejecting contact.
    return map_bounds_clear(map,fmin(double(from.x),to.x)-radius,fmin(double(from.z),to.z)-radius,
                            fmax(double(from.x),to.x)+radius,fmax(double(from.z),to.z)+radius);
}
// Without a blocker output, only CLEAR vs obstructed is meaningful. With
// one, enumerate every overlap to preserve stationary-first, stable order.
SweepStatus sweep_actors(const Actors *a,uint32_t i,const spatial::Point &from,const spatial::Point &to,
                         uint32_t *blocking=nullptr,uint32_t *witness=nullptr){
    if(blocking)*blocking=UINT32_MAX;
    const double dx=double(to.x)-from.x,dz=double(to.z)-from.z;
    const double cx=double(from.x)+dx*.5,cz=double(from.z)+dz*.5,speed2=dx*dx+dz*dz;
    const float mx=float(cx),mz=float(cz);
    const double ex=fabs(double(mx)-cx),ez=fabs(double(mz)-cz);
    const float search=detail::conservative_radius(double(a->rows[i].radius)+a->max_radius+
        sqrt(speed2)*.5+length(ex,ez));
    StationaryVisit visit{a,&from,dx,dz,speed2,i,blocking!=nullptr};
    // A previous failed edge into this cell may have found a real body.
    // Revalidate the witness against the NEW segment and the same broad
    // phase circle/box; never infer that a failed edge blocks other edges.
    // The grid and old_positions are immutable for this search.
    if(witness&&!blocking){
        const uint32_t j=*witness;
        if(j<a->count&&isfinite(search)){
            const auto &b=a->old_positions[j];
            const double ex=double(b.x)-mx,ez=double(b.z)-mz;
            if(double(b.x)>=double(mx)-search&&double(b.x)<=double(mx)+search&&
               double(b.z)>=double(mz)-search&&double(b.z)<=double(mz)+search&&
               ex*ex+ez*ez<=double(search)*search&&overlaps_old_body(visit,j))return SWEEP_OTHER;
        }
        *witness=UINT32_MAX;
    }
    const auto result=spatial::grid_visit_radius(a->grid,mx,mz,search,clear_stationary_sweep,&visit);
    if(result.status!=spatial::SPATIAL_OK)return SWEEP_OTHER;
    if(result.stopped){if(witness&&!blocking)*witness=visit.blocker;return SWEEP_OTHER;}
    if(blocking)*blocking=visit.blocker;
    return visit.blocker==UINT32_MAX?SWEEP_CLEAR:visit.stationary?SWEEP_STATIONARY:SWEEP_OTHER;
}
SweepStatus sweep(const Actors *a,uint32_t i,const spatial::Point &from,const spatial::Point &to,
                  uint32_t *blocking=nullptr,uint32_t *witness=nullptr) {
    if(blocking)*blocking=UINT32_MAX;
    if(!terrain_sweep(a->world->map,a->rows[i].radius,from,to))return SWEEP_TERRAIN;
    return sweep_actors(a,i,from,to,blocking,witness);
}
} // namespace
namespace detail {
// Integrate real weighted distance along the segment, splitting at every
// crossed cell boundary. Each portion uses the existing conservative
// swept footprint, so skipping flow waypoints cannot cut blocked corners.
// Uniform open terrain is a convex rectangle: only endpoint clearance is
// necessary, giving the large empty-map/100k formation a constant-time LOS.
bool terrain_line_cost(const TerrainMap *map,const FlowField *field,float radius,const spatial::Point &from,
                       const spatial::Point &to,uint16_t uniform,double *out){
    if(!uniform)return flow_line_cost(field,map,radius,from.x,from.z,to.x,to.z,out);
    const double dx=double(to.x)-from.x,dz=double(to.z)-from.z,cell=map_cell_size(map);
    const double distance=length(dx,dz)/cell;
    if(!isfinite(distance))return false;
    uint32_t first{},last{};
    if(!map_world_to_cell(map,from.x,from.z,&first)||!map_world_to_cell(map,to.x,to.z,&last))return false;
    auto in_graph=[&](uint32_t c){uint32_t next{};const auto state=flow_next(field,map,c,&next);
        return state==FlowStatus::step||state==FlowStatus::reached;};
    if(!in_graph(first)||!in_graph(last))return false;
    // Both actual swept bounds and the shared graph's rectangular centre
    // domain are convex on a fully uniform unobstructed map. Partial
    // uniform shortcuts pass an independently proven clear segment.
    if(!terrain_sweep(map,radius,from,from)||!terrain_sweep(map,radius,to,to))return false;
    *out=distance*uniform;return true;
}
// Two perpendicular approaches can be mutually blocked before either reaches
} // namespace detail
namespace {
// their common cell center, with no free full-cell retreat behind them. Let
// the higher stable entity yield a *physical* partial step away from the
// lower priority claimant. Use the same old-position sweep and final
// simultaneous conflict resolution; never move any stationary actor.
bool yield_clearance(const Actors *a,uint32_t row,uint32_t blocker,float x,float z,double budget,spatial::Point *out){
    if(blocker>=a->count||a->rows[blocker].priority>=a->rows[row].priority||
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
struct DetourRect {uint32_t x0,z0,x1,z1;};
DetourRect detour_rect(const TerrainMap *map,uint32_t cell,uint32_t ring){
    const uint32_t columns=map_columns(map),rows=map_rows(map),cx=cell%columns,cz=cell/columns;
    return {cx>ring?cx-ring:0,cz>ring?cz-ring:0,
            uint32_t(fmin(double(columns),double(cx)+ring+1)),uint32_t(fmin(double(rows),double(cz)+ring+1))};
}
// Keep reachability/queued state in two low bits; each of four cardinal
// incoming edges plus the virtual real start has tested and clear bits.
// A failed edge never makes the destination cell unreachable.
enum CellSearch : uint16_t { CELL_UNKNOWN, CELL_REACHABLE, CELL_UNREACHABLE, CELL_QUEUED };
enum DetourEdge : uint8_t { EDGE_NORTH,EDGE_EAST,EDGE_SOUTH,EDGE_WEST,EDGE_VIRTUAL,EDGE_COUNT };
constexpr uint16_t cell_state_mask=CELL_QUEUED;
constexpr unsigned edge_shift=2;
static_assert(edge_shift+2*EDGE_COUNT<=sizeof(uint16_t)*8);
struct DetourScratch {
    DetourRect rect;
    uint32_t width,tail;
    uint16_t cells[detour_cells];
    uint32_t witness[detour_cells];
    DetourNode queue[detour_cells];
};
uint32_t detour_index(const DetourScratch &scratch,uint32_t x,uint32_t z){
    return (x-scratch.rect.x0)+(z-scratch.rect.z0)*scratch.width;
}
// Breadth-first local graph over cell centers, plus virtual actual start.
// Every distinct edge checks the same swept terrain and spatial collision
// used for real movement. Stable cardinal neighbor order breaks ties.
// The two searches share only immutable geometric evidence, never queue
// membership or the narrow search's path/first-step choices.
bool detour_search(const Actors *a,uint32_t row,const RouteSlot &route,uint32_t cell,uint32_t desired,
                   DetourRect rect,DetourScratch &scratch,uint32_t target,uint64_t initial,DetourResult *out) {
    const auto *map=a->world->map;
    const auto &p=a->old_positions[row];
    const uint32_t columns=map_columns(map);
    uint32_t head=0;scratch.tail=0;
    auto enqueue=[&](uint32_t next,const spatial::Point &from,uint32_t first,uint32_t steps,DetourEdge edge) {
        const uint32_t x=next%columns,z=next/columns;
        if(x<rect.x0||x>=rect.x1||z<rect.z0||z>=rect.z1)return;
        const uint32_t index=detour_index(scratch,x,z);
        auto &bits=scratch.cells[index];
        const auto state=CellSearch(bits&cell_state_mask);
        if(state==CELL_QUEUED||state==CELL_UNREACHABLE)return;
        if(state==CELL_UNKNOWN){
            const auto status=flow_check_to(route.field,map,next,target);
            if(status!=FlowStatus::step&&status!=FlowStatus::reached){bits=CELL_UNREACHABLE;return;}
            bits=CELL_REACHABLE;scratch.witness[index]=UINT32_MAX;
        }
        const uint16_t tested=uint16_t(1u<<(edge_shift+edge)),clear=uint16_t(tested<<EDGE_COUNT);
        if((bits&tested)&&!(bits&clear))return;
        spatial::Point to{row,0,0};
        if(!(bits&tested)){
            bits|=tested;
            if(!map_cell_center(map,next,&to.x,&to.z)||sweep(a,row,from,to,nullptr,scratch.witness+index)!=SWEEP_CLEAR)return;
            bits|=clear;
        }else if(!map_cell_center(map,next,&to.x,&to.z))return;
        bits=uint16_t((bits&~cell_state_mask)|CELL_QUEUED);
        if(first==no_waypoint&&!identical_position(p,to))first=next;
        scratch.queue[scratch.tail++]={next,first,steps+uint32_t(!identical_position(from,to))};
    };
    auto adjacent=[&](uint32_t from,const spatial::Point &position,uint32_t first,uint32_t steps,bool virtual_start) {
        const uint32_t x=from%columns,z=from/columns;
        if(z>rect.z0)enqueue(from-columns,position,first,steps,virtual_start?EDGE_VIRTUAL:EDGE_NORTH);
        if(x+1<rect.x1)enqueue(from+1,position,first,steps,virtual_start?EDGE_VIRTUAL:EDGE_EAST);
        if(z+1<rect.z1)enqueue(from+columns,position,first,steps,virtual_start?EDGE_VIRTUAL:EDGE_SOUTH);
        if(x>rect.x0)enqueue(from-1,position,first,steps,virtual_start?EDGE_VIRTUAL:EDGE_WEST);
    };
    // A unit may be between centers when a collision is first encountered.
    // Prefer a direct safe step to an adjacent center; current center remains
    // another valid edge to retreat around a close blocker.
    adjacent(cell,p,no_waypoint,0,true);
    enqueue(cell,p,no_waypoint,0,EDGE_VIRTUAL);
    while(head<scratch.tail){
        const auto n=scratch.queue[head++];
        uint64_t distance{};
        const auto status=flow_check_to(route.field,map,n.cell,target,desired==no_waypoint?&distance:nullptr);
        if(n.first!=no_waypoint&&(status==FlowStatus::step||status==FlowStatus::reached)&&
           (desired==no_waypoint?distance<initial:n.cell==desired)){
            *out={n.cell,n.first,n.steps};
            return true;
        }
        spatial::Point center{row,0,0};
        if(!map_cell_center(map,n.cell,&center.x,&center.z))return false;
        adjacent(n.cell,center,n.first,n.steps,false);
    }
    return false;
}
bool detour(const Actors *a,uint32_t row,const RouteSlot &route,uint32_t cell,uint32_t desired,DetourResult *out) {
    const auto *map=a->world->map;
    const uint32_t target=destination(route,*a->rows[row].order);
    uint64_t initial{};
    const auto status=flow_check_to(route.field,map,cell,target,&initial);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return false;
    DetourScratch scratch;
    scratch.rect=detour_rect(map,cell,a->detour_max_ring);
    scratch.width=scratch.rect.x1-scratch.rect.x0;
    memset(scratch.cells,0,size_t(scratch.width)*(scratch.rect.z1-scratch.rect.z0)*sizeof(uint16_t));
    // Prefer the narrow route exactly as before. If no local progress is
    // possible, restart the wider BFS with independent visitation, but
    // retain results for the same directed edges in the same snapshot.
    if(detour_search(a,row,route,cell,desired,detour_rect(map,cell,a->detour_near_ring),scratch,target,initial,out))return true;
    if(a->detour_max_ring<=a->detour_near_ring)return false;
    const uint32_t columns=map_columns(map);
    for(uint32_t i=0;i<scratch.tail;++i){
        const uint32_t visited=scratch.queue[i].cell;
        auto &bits=scratch.cells[detour_index(scratch,visited%columns,visited/columns)];
        bits=uint16_t((bits&~cell_state_mask)|CELL_REACHABLE);
    }
    return detour_search(a,row,route,cell,desired,scratch.rect,scratch,target,initial,out);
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
        uint16_t direct_uniform=uniform;
        // An unweighted clear segment proves the whole footprint sweep
        // and graph membership without DDA. Only use the shortcut if the
        // straight cost is strictly below even the Manhattan lower bound
        // on the stored path, with conservative floating summation slack.
        // Near equality keeps the previous exact weighted comparison.
        if(!direct_uniform){
            const auto cols=map_columns(map);
            const double lower=fabs(double(cell%cols)-double(target%cols))+fabs(double(cell/cols)-double(target/cols))+slack;
            const double line=distance/size;
            const double terms=double(cols)+map_rows(map)+1;
            const double roundoff=8*terms*DBL_EPSILON*fmax(1.,line);
            if(line+roundoff<lower&&flow_uniform_segment(route.field,map,p.x,p.z,goal.x,goal.z,radius))direct_uniform=1;
        }
        if(terrain_line_cost(map,route.field,radius,p,goal,direct_uniform,&cost)&&
           (direct_uniform||(flow_path_cost(route.field,map,cell,target,&tree_cost)&&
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
        if((row.owner != row.order->authorized_owner)||
           !ecs::ecs_has(a->world->ecs,row.order->authorized_owner,a->world->player)){
            a->states[i]=MOVE_STALE;continue;
        }
        const auto *route = route_slot(a, row.order->route);
        if (!route) { a->states[i] = MOVE_STALE; continue; }
        // An intact authorized route can wait for physical support/reduced load.
        // Do not turn zero capability into an obstacle search or retry loop.
        if(row.speed==0&&mobility_immobile(*a->world,row.entity)){a->states[i]=MOVE_TRAVELLING;continue;}
        if (!route->valid) { a->states[i] = MOVE_NO_PATH; continue; }
        uint32_t cell{}, next{};
        if (!map_world_to_cell(a->world->map, p.x, p.z, &cell)) { a->states[i] = MOVE_NO_PATH; continue; }
        const uint32_t target=destination(*route,*row.order);
        // Retained waypoints and detour goals still require exact current
        // route reachability; only a newly planned waypoint consumes next.
        const bool needs_next=row.order->waypoint==no_waypoint&&row.order->detour_goal==no_waypoint;
        const auto flow=needs_next?flow_step_to(route->field,a->world->map,cell,target,&next):
                                   flow_check_to(route->field,a->world->map,cell,target);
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
            reached_waypoint(*row.order,waypoint);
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
struct ResolveContext { Actors *a; bool old_snapshot; };
void resolve_moves(void *opaque, size_t begin, size_t end) {
    const auto &context = *static_cast<const ResolveContext *>(opaque);
    auto *a = context.a;
    for (size_t n = begin; n < end; ++n) {
        const uint32_t i = uint32_t(n);
        if (!a->accepted[i]) continue;
        const auto &p = a->proposed[i];
        const auto step = length(double(p.x) - a->old_positions[i].x, double(p.z) - a->old_positions[i].z);
        const float radius = detail::conservative_radius(double(a->rows[i].radius) + a->max_radius + step + a->max_step);
        Visit visit{a, i};
        // Both endpoints satisfy the same conservative bound: at a collision
        // time t, separation from either endpoint can grow by at most
        // |step_i| + max_step. The exact visitor reads both trajectories,
        // never the snapshot position; its early stop is order-independent.
        const auto &center = context.old_snapshot ? a->old_positions[i] : p;
        const auto result = spatial::grid_visit_radius(a->grid, center.x, center.z, radius, nonconflicting, &visit);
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
} // namespace
bool actors_tick(Actors *a, float dt, jobs::JobPool *pool) {
    if (!a || a->access_batch || !isfinite(dt) || dt <= 0 || !mobility_flush(*a->world)||!ecs::ecs_lock_structure(a->world->ecs)) return false;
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
        bool reuse = true;
        for (uint32_t i = 0; i < a->count; ++i) {
            const auto &p = a->proposed[i], &old = a->old_positions[i];
            if (a->accepted[i]) {
                max_step = fmax(max_step, length(double(p.x) - old.x, double(p.z) - old.z));
                // Preserve the removed rebuild's validation of every point.
                reuse &= spatial::grid_contains(a->grid, p.x, p.z);
            } else {
                // Old positions are already validated. If a failed proposal
                // retained a displaced endpoint, use the original path.
                reuse &= identical_position(old, p);
            }
        }
        a->max_step = detail::conservative_radius(max_step);
        if (max_step > 0) {
            ResolveContext resolve{a, reuse};
            ok = (reuse || detail::rebuild(a, a->proposed, a->count)) && dispatch(a, pool, resolve_moves, &resolve);
        }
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
                    reached_waypoint(*row.order,row.order->waypoint);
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
