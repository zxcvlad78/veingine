#pragma once
#include "simulation/economy/logistics.hpp"

namespace veingine::examples::veinbash {
struct Construction;
enum ConstructionStatus {
    CONSTRUCTION_OK, CONSTRUCTION_INVALID, CONSTRUCTION_OWNER, CONSTRUCTION_PLACEMENT,
    CONSTRUCTION_INSUFFICIENT, CONSTRUCTION_NO_PATH, CONSTRUCTION_BLOCKED, CONSTRUCTION_LIMIT,
    CONSTRUCTION_BUSY, CONSTRUCTION_INTERRUPTED, CONSTRUCTION_CAPACITY
};
enum ConstructionPhase : uint8_t {
    CONSTRUCTION_WAITING, CONSTRUCTION_TO_SITE, CONSTRUCTION_WORKING,
    CONSTRUCTION_PAUSED, CONSTRUCTION_COMPLETE
};
struct ConstructionTask {
    ecs::EcsEntity owner, worker;
    RouteHandle route;
    uint64_t elapsed_ns;
    ConstructionPhase phase;
    ConstructionStatus status;
    RouteProgressTracker progress{};
    AccessRetryHistory failed_access{};
};
// Setup before gameplay, owner thread. World, actors, logistics and definitions
// outlive the runtime; failed component setup requires discarding the world.
Construction *construction_create(World *,Actors *,Logistics *,const EconomyDefinitions *,uint32_t site_limit);
// Lifetime placement budget (including completed sites), not a presentation counter.
uint32_t construction_remaining(const Construction *);
void construction_destroy(Construction *);
// Reserve site footprint and register real empty stock; all failures roll back
// site/entity/footprint. The player's live completed HQ is required.
ConstructionStatus construction_place(Construction *,ecs::EcsEntity owner,uint32_t definition,
                                      float x,float z,ecs::EcsEntity *out);
// Optional manual transfer, only from an owned worker physically at access.
ConstructionStatus construction_deliver(Construction *,ecs::EcsEntity owner,ecs::EcsEntity worker,
                                        ecs::EcsEntity site,ResourceAmount);
// Worker may only serve one construction site; cancel other logistics first.
// Inputs must exist in site inventory; route time never counts as construction.
ConstructionStatus construction_assign(Construction *,ecs::EcsEntity owner,ecs::EcsEntity worker,
                                       ecs::EcsEntity site,bool replace_order=false);
// Cancels work/owned route, retaining site, inventory and completed work time.
// stop_route=false releases assignment after a newly accepted movement order.
ConstructionStatus construction_cancel(Construction *,ecs::EcsEntity owner,ecs::EcsEntity site,bool stop_route=true);
bool construction_task(const Construction *,ecs::EcsEntity site,ConstructionTask *);
// Query/cancel only a worker's active site assignment, not unrelated sites.
bool construction_retire_dead_worker(Construction *,ecs::EcsEntity);
bool construction_worker_site(const Construction *,ecs::EcsEntity worker,ecs::EcsEntity *out);
ConstructionStatus construction_cancel_worker(Construction *,ecs::EcsEntity owner,ecs::EcsEntity worker,bool stop_route=true);
// Fixed integer interval, after actor movement. Material consumption is one
// atomic transition; construction finishes only when physical work is complete.
bool construction_tick(Construction *,uint64_t dt_ns);
} // namespace veingine::examples::veinbash
