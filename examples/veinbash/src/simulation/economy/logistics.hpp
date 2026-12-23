#pragma once
#include "simulation/actors/actors.hpp"
#include "content/economy_content.hpp"
#include "simulation/economy/inventory.hpp"

namespace veingine::examples::veinbash {
struct Logistics;
enum LogisticsStatus {
    LOGISTICS_OK,
    LOGISTICS_INVALID,
    LOGISTICS_STALE,
    LOGISTICS_OWNER,
    LOGISTICS_TOOL,
    LOGISTICS_NO_PATH,
    LOGISTICS_BLOCKED,
    LOGISTICS_CAPACITY,
    LOGISTICS_LIMIT,
    LOGISTICS_INSUFFICIENT,
    LOGISTICS_INTERRUPTED
};
enum LogisticsPhase : uint8_t {
    LOGISTICS_TO_DEPOSIT,
    LOGISTICS_EXTRACTING,
    LOGISTICS_TO_STORAGE,
    LOGISTICS_DELIVERING,
    LOGISTICS_COMPLETE,
    LOGISTICS_PAUSED,
    LOGISTICS_TO_SOURCE,
    LOGISTICS_LOADING
};
enum LogisticsKind : uint8_t { LOGISTICS_GATHER, LOGISTICS_HAUL };
enum LogisticsCommitKind : uint8_t { LOGISTICS_COMMIT_NONE, LOGISTICS_COMMIT_EXTRACT, LOGISTICS_COMMIT_PICKUP, LOGISTICS_COMMIT_DROP };
// A presentation-readable record of the last successful physical inventory
// operation. A nonzero tick is meaningful only on the current logistics tick;
// amount is the real atomic batch, not a guessed cargo/animation delta.
struct LogisticsCommit {
    uint64_t tick{},amount{};
    LogisticsCommitKind kind{LOGISTICS_COMMIT_NONE};
    bool depleted{};
};
struct LogisticsTask {
    // deposit is the gather deposit or the haul source building; storage is
    // always the destination building.
    ecs::EcsEntity owner, deposit, storage;
    uint32_t deposit_index;
    RouteHandle route;
    uint64_t elapsed_ns;
    LogisticsPhase phase;
    LogisticsStatus status;
    LogisticsKind kind{LOGISTICS_GATHER};
    uint32_t resource{}; // actual requested/deposited resource
    // Haul only: finite amount, current physical load, total already delivered.
    // Previously held actor stock never counts toward picked-up/delivered units.
    uint64_t requested{}, loaded{}, delivered{};
    bool queued_access{}; // actual queue staging route or waiting to reserve a legal access cell
    bool release_pending{},release_storage{}; // completed worker physically leaves its previous access
    LogisticsCommit commit{};
    RouteProgressTracker progress{};
    AccessRetryHistory failed_access{};
};
struct LogisticsAccess { float x, z, range; };
enum RecipePhase : uint8_t { RECIPE_RUNNING, RECIPE_COMPLETE, RECIPE_PAUSED };
struct RecipeTask {
    ecs::EcsEntity owner;
    uint32_t recipe;
    uint64_t elapsed_ns;
    RecipePhase phase;
    LogisticsStatus status;
};
// Setup before bootstrap. World, actors and immutable definitions must outlive
// logistics. Failed setup/initial inventory registration requires discarding
// the partially bootstrapped world (no rollback of ECS registrations).
Logistics *logistics_create(World *, Actors *, const EconomyDefinitions *, InventoryConfig);
void logistics_destroy(Logistics *);
InventoryLedger *logistics_inventory(Logistics *);
InventoryStatus logistics_register_actor(Logistics *, ecs::EcsEntity);
// Runtime recruit inventory starts empty; tools must be physically obtained.
InventoryStatus logistics_register_recruited_actor(Logistics *, ecs::EcsEntity);
InventoryStatus logistics_register_building(Logistics *, ecs::EcsEntity);
// Placement preflight: does not modify terrain or ECS. Ensures the candidate's
// storage access goal has worker clearance, and its footprint cannot block an
// existing storage access goal or occupied deposit cell. The caller still
// validates building placement.
bool logistics_storage_placement_clear(const Logistics *, uint32_t building_definition, float x, float z);
// Actual transformed access point for a live owned building (including an
// unfinished construction site with authored access). No mutation.
bool logistics_building_access(const Logistics *, ecs::EcsEntity owner, ecs::EcsEntity building,
                               LogisticsAccess *out);
// Source must be a live finished owned storage, actor stationary at its actual
// access point, with no pending logistics task (including paused work),
// and requested resource an authored tool. Already-held tools
// are equipped without taking another copy; otherwise consume exactly one
// stock item via the ledger's atomic transfer-and-equip transition.
LogisticsStatus logistics_equip_from_storage(Logistics *,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                             ecs::EcsEntity storage,uint32_t resource);
// Equip an already-carried unreserved item directly; otherwise atomically
// transfer and reserve one compatible item at an actual owned storage access.
InventoryStatus logistics_equip_slot_from_storage(Logistics *,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                                 ecs::EcsEntity storage,uint32_t slot,uint32_t resource);
void logistics_finish_bootstrap(Logistics *);
bool logistics_bootstrap_finished(const Logistics *);
ecs::EcsEntity logistics_deposit_entity(const Logistics *, uint32_t index);
// Resolve actual source transform and authored access range, not initial coordinates.
bool logistics_deposit_access(const Logistics *,uint32_t index,LogisticsAccess *);
// Assignment replaces an old task only after authority/tool/targets validated.
// Occupied access accepts a queued order when configured; irrecoverable route
// failure is explicit paused state. Cargo is never discarded.
// External movement orders should cancel first. Different route or interruption
// is detected automatically. Retry explicitly revalidates the current state.
LogisticsStatus logistics_assign(Logistics *, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                 ecs::EcsEntity deposit, ecs::EcsEntity storage,bool *accepted=nullptr);
// Finite transfer order between owned physical building inventories. May
// require multiple trips; source stock is not reserved remotely. Cargo is
// transferred only at actual access range and preserved on cancellation,
// insufficient stock, full destination, interrupted movement or stale targets.
LogisticsStatus logistics_haul(Logistics *, ecs::EcsEntity owner, ecs::EcsEntity actor,
                               ecs::EcsEntity source, ecs::EcsEntity destination, ResourceAmount,bool *accepted=nullptr);
// stop_route=false releases the task without stopping a newly accepted move.
LogisticsStatus logistics_cancel(Logistics *, ecs::EcsEntity owner, ecs::EcsEntity actor,bool stop_route=true);
LogisticsStatus logistics_retry(Logistics *, ecs::EcsEntity owner, ecs::EcsEntity actor);
bool logistics_task(const Logistics *, ecs::EcsEntity actor, LogisticsTask *);
// Fixed integer simulation interval, called after actors_tick, owner thread.
// No stock transfer outside actual interaction distance. At most one timed
// extraction batch/recipe batch per task per tick; unused route time is not work.
bool logistics_tick(Logistics *, uint64_t dt_ns);
uint64_t logistics_tick_id(const Logistics *);
// A single authored recipe batch, on its actual building definition.
// Inputs must remain available on sampled work ticks; stock transition atomic.
LogisticsStatus logistics_recipe_start(Logistics *, ecs::EcsEntity owner, ecs::EcsEntity building,
                                       uint32_t recipe);
LogisticsStatus logistics_recipe_cancel(Logistics *, ecs::EcsEntity owner, ecs::EcsEntity building);
bool logistics_recipe_task(const Logistics *, ecs::EcsEntity building, RecipeTask *);
} // namespace veingine::examples::veinbash
