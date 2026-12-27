#pragma once
#include "simulation/actors/actor_detail.hpp"
#include <math.h>

namespace veingine::examples::veinbash::detail {
constexpr uint32_t no_waypoint = UINT32_MAX; // sentinel, never a valid terrain cell
// Endpoints originate as finite binary32 world coordinates. Their differences
// and squared sum are far inside binary64 range; no hypot overflow scaling
// is needed in this hot loop.
inline double length(double x, double z) { return sqrt(x * x + z * z); }
// Exact swept-circle overlap for two relative trajectories over one tick.
// Coordinates/velocities and radius originate as finite binary32 values
// or their differences/sums; binary64 intermediates remain finite. The
// caller may reuse vx*vx+vz*vz for a moving circle vs stationary bodies.
inline bool relative_paths_overlap(double x,double z,double vx,double vz,double speed2,double radius){
    const double projection=speed2>0?-(x*vx+z*vz)/speed2:0;
    const double t=projection<=0?0:projection>=1?1:projection;
    const double cx=x+vx*t,cz=z+vz*t;
    return cx*cx+cz*cz<radius*radius;
}
inline RouteSlot *route_slot(Actors *a, RouteHandle handle) {
    if (!handle.generation || handle.index >= a->config.max_routes) return nullptr;
    auto &s = a->routes[handle.index];
    return s.generation == handle.generation ? &s : nullptr;
}
inline void bump(uint64_t &v){if(v!=UINT64_MAX)++v;}
inline uint32_t destination(const RouteSlot &route,const MoveOrder &order){
    return order.destination==no_waypoint?route.goal:order.destination;
}
inline bool less_entity(ecs::EcsEntity a, ecs::EcsEntity b) {
    return a.index < b.index || (a.index == b.index && a.generation < b.generation);
}
inline bool selected(const Actors *a,uint32_t count,ecs::EcsEntity e){
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(less_entity(a->spawned[mid],e))lo=mid+1;else hi=mid;}
    return lo<count&&(a->spawned[lo] == e);
}
// Shared route-cache operations. Command-side calls must not borrow movement
// snapshot columns; tick-side refresh runs under the world's structure lock.
ActorStatus acquire_route(Actors *,uint32_t goal,float radius,RouteHandle *);
ActorStatus acquire_selected_route(Actors *,uint32_t goal,float radius,uint32_t count,
                                   RouteHandle *,RouteSlot *staged,RouteSlot **);
void commit_selected_route(Actors *,RouteHandle,RouteSlot &staged);
bool update_routes(Actors *);
// Exact weighted segment integration shared by planning and access ranking.
bool terrain_line_cost(const TerrainMap *,const FlowField *,float radius,const spatial::Point &from,
                       const spatial::Point &to,uint16_t uniform,double *);
} // namespace veingine::examples::veinbash::detail
