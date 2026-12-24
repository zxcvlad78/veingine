#pragma once
#include "simulation/actors/actors.hpp"
#include <string.h>
namespace veingine::examples::veinbash {
// Shared cold adapter for native progress/retry state owned by movement-based
// systems. Row members are reflected by each owning checkpoint descriptor;
// never copy runtime RouteHandle/revision or native padding into a file.
template<typename Row> bool route_monitor_checkpoint_valid(const Row &r){
    if(r.failed_count>access_failed_slot_limit||(!r.failed_current&&r.failed_count)||
       r.best_distance<0||r.best_detour_distance<0||r.best_waypoint_distance<0||r.best_target_distance<0)return false;
    if(!r.progress_current&&(r.target_observed||r.stalled_ns||r.best_rank!=UINT64_MAX||r.best_detour_goal!=UINT32_MAX||
       r.best_detour_steps!=UINT32_MAX||r.best_waypoint_goal!=UINT32_MAX||r.best_distance||r.best_detour_distance||
       r.best_waypoint_distance||r.best_target_distance))return false;
    for(uint32_t i=r.failed_count;i<access_failed_slot_limit;++i)if(r.failed_slots[i])return false;
    for(uint32_t i=0;i<r.failed_count;++i)for(uint32_t j=0;j<i;++j)if(r.failed_slots[i]==r.failed_slots[j])return false;
    return true;
}
template<typename Row> bool route_monitor_checkpoint_cells(const Row &r,uint32_t cells){
    if((r.best_detour_goal!=UINT32_MAX&&r.best_detour_goal>=cells)||(r.best_waypoint_goal!=UINT32_MAX&&r.best_waypoint_goal>=cells))return false;
    for(uint32_t i=0;i<r.failed_count;++i)if(r.failed_slots[i]>=cells)return false;
    return true;
}
template<typename Row> bool route_monitor_checkpoint_capture(Row &r,const MoveOrder &m,uint64_t revision,
                                                              const RouteProgressTracker &p,const AccessRetryHistory &f){
    r.progress_current=p.route==m.route&&p.revision==revision;
    if(r.progress_current){
        r.stalled_ns=p.stalled_ns;r.best_rank=p.best_rank;r.best_distance=p.best_distance;
        r.best_detour_goal=p.best_detour_goal;r.best_detour_steps=p.best_detour_steps;r.best_detour_distance=p.best_detour_distance;
        r.best_waypoint_goal=p.best_waypoint_goal;r.best_waypoint_distance=p.best_waypoint_distance;
        r.best_target_distance=p.best_target_distance;r.target_observed=p.target_observed;
    }
    r.failed_current=f.revision==revision;
    if(r.failed_current){r.failed_count=f.count;if(r.failed_count>access_failed_slot_limit)return false;memcpy(r.failed_slots,f.slots,r.failed_count*sizeof(uint32_t));}
    return route_monitor_checkpoint_valid(r);
}
template<typename Row> void route_monitor_checkpoint_restore(const Row &r,const MoveOrder &m,uint64_t revision,
                                                             RouteProgressTracker *p,AccessRetryHistory *f){
    *p={};*f={};
    if(r.progress_current)*p={m.route,revision,r.stalled_ns,r.best_rank,r.best_distance,r.best_detour_distance,
        r.best_waypoint_distance,r.best_target_distance,r.best_detour_goal,r.best_detour_steps,r.best_waypoint_goal,r.target_observed};
    if(r.failed_current){f->revision=revision;f->count=r.failed_count;memcpy(f->slots,r.failed_slots,r.failed_count*sizeof(uint32_t));}
}
}
