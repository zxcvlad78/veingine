#pragma once
#include "simulation/world/world.hpp"
#include "content/appearance.hpp"
#include "veingine/jobs/pool.hpp"

namespace veingine::examples::veinbash {
struct Actors;
struct ActorRuntimeConfig {
    uint32_t max_actors, max_routes;
    size_t max_flow_bytes; // explicit budget per route; max_routes bounds aggregate
    uint64_t estimated_move_cost; // job policy work units per actor
    // Physical Chebyshev search radii in metres; both zero selects legacy
    // 2/4 cell technical budgets for existing callers. Explicit values must
    // be finite, positive, ordered and fit the bounded 16-cell scratch radius.
    float detour_near_metres{}, detour_max_metres{};
    const AppearanceLayout *appearances{};uint32_t appearance_count{};
    uint32_t max_bodies{}; // live + persistent corpses; zero = legacy max_actors
};
struct ActorSpawn {
    ecs::EcsEntity owner;
    uint32_t definition;
    float x, z;
    float body_scale{}; // zero samples from the authored range
    uint64_t appearance_seed{}; // zero uses deterministic spawn sequence
    uint64_t appearance_code{UINT64_MAX}; // automatic unless explicitly authored
};
enum ActorStatus { ACTORS_OK, ACTORS_INVALID, ACTORS_LIMIT, ACTORS_OCCUPIED, ACTORS_NO_PATH, ACTORS_SETUP_REJECTED, ACTORS_INTERNAL };
struct ActorRuntimeStats {
    uint32_t actors, travelling, moved, blocked, arrived, unreachable;
    size_t scratch_bytes, spatial_bytes, route_bytes, terrain_bytes;
    // Lifetime counters, saturating; cache_full includes requests for which
    // a selected-only transactional replacement subsequently succeeds.
    uint64_t route_requests{},route_cache_hits{},route_builds{},route_rebuilds{},route_cache_full{};
    uint64_t access_snapshot_builds{};
    uint32_t bodies{},corpses{},retirement_pending{}; // actual spatial+reservation rebuild attempts
};
// One runtime for one authoritative world. ECS owns all persistent actor state.
// This object owns bounded route caches and reusable spatial/simulation scratch.
// Owner-thread APIs must not overlap ECS structural mutations. A supplied job
// pool must outlive the call; workers only visit the immutable snapshots.
Actors *actors_create(World *, ActorRuntimeConfig);
void actors_destroy(Actors *);
ActorRuntimeStats actors_stats(const Actors *);
uint32_t actor_body_limit(const ActorRuntimeConfig &);
bool actors_retire_bodies(Actors *,const ecs::EcsEntity *,uint32_t count,uint64_t death_tick);
bool actors_refresh_population(Actors *);
// Atomic batch spawn; all positions/owners/definitions/circles checked before
// ECS mutation. Caller provides count output slots, values unchanged on failure.
ActorStatus actors_spawn(Actors *, const ActorSpawn *, uint32_t count, ecs::EcsEntity *out);
// Single private spawn transaction. Setup may attach state to the newborn,
// but must not re-enter Actors, publish the handle, or mutate other actors.
// A false prepare triggers rollback (undo any attached state) and despawn;
// success alone advances the appearance sequence and publishes the handle.
struct ActorSpawnSetup {void *context;bool (*prepare)(void *,ecs::EcsEntity);bool (*rollback)(void *,ecs::EcsEntity);};
ActorStatus actors_spawn_with(Actors *,const ActorSpawn &,ActorSpawnSetup,ecs::EcsEntity *out);
// Shared flow field to the cell containing the selected point. A group can use
// a common route, conservative maximum radius; authorization is per actor owner.
// Commands with invalid targets or actors do not replace the previous orders.
ActorStatus actors_move(Actors *, ecs::EcsEntity owner, const ecs::EcsEntity *, uint32_t count, float x, float z);
// Player ground-order: reserve distinct reachable, spaced cell destinations
// near the selected point. One shared flow tree, not one full field per unit.
// Blocked player clicks choose the nearest reachable clear cell; exact
// interaction orders use actors_move. Invalid/duplicate/foreign members or
// insufficient space reject without replacing previously issued movement.
ActorStatus actors_move_formation(Actors *,ecs::EcsEntity owner,const ecs::EcsEntity *,uint32_t count,float x,float z);
// A logistics tick may batch owner-thread access commands against one actual
// spatial snapshot and updated cell reservations. No actor spawn/despawn/tick
// or external mutation of actor Transform/Motion/MoveOrder membership/values
// while open. Task structural mutations are permitted: the cached snapshot
// retains only generation-bearing handles and copied physical data, never
// borrowed ECS columns. Standalone commands open/close a temporary batch.
bool actors_access_begin(Actors *);
void actors_access_end(Actors *);
// Reserve a reachable, unoccupied physical cell center strictly within the
// supplied interaction circle. OCCUPIED means all legal cells are currently
// claimed/occupied; NO_PATH means no reachable legal cell. No new movement on failure.
ActorStatus actors_move_access(Actors *,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range);
// Additional read-only destination predicate, evaluated on reachable clear
// cell centers. The callback must not mutate the world or actors runtime.
using AccessPredicate=bool (*)(void *,float x,float z);
ActorStatus actors_move_access_filtered(Actors *,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,
                                       AccessPredicate,void *context);
// Bounded per-travel-leg exclusions. A failed physical approach is not
// immediately reissued to the same reserved cell; map changes invalidate
// the previous failure snapshot. Exhaustion reports NO_PATH, not an
// unbounded orbit through the same alternatives.
inline constexpr uint32_t access_failed_slot_limit=16;
struct AccessRetryHistory {
    uint64_t revision{};
    uint32_t count{},slots[access_failed_slot_limit]{};
};
ActorStatus actors_retry_access(Actors *,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                float x,float z,float range,AccessRetryHistory *);
// Revalidate the actor's current reserved access target against physical
// occupancy, claims and actual interaction range (not intermediate traffic).
bool actors_access_target_available(Actors *,ecs::EcsEntity actor,float x,float z,float range);
// Both global flow progress and intrinsic local BFS progress. Local
// rank can decrease while the global rank increases around a physical crowd.
// Invalid/stale/no-route leaves output unchanged.
struct RouteProgress {
    uint64_t rank{};
    double metres{};
    uint32_t detour_goal{UINT32_MAX},detour_steps{};
    double detour_metres{};
    uint32_t waypoint_goal{UINT32_MAX},destination{UINT32_MAX};
    double waypoint_metres{},target_metres{};
};
struct RouteProgressTracker {
    RouteHandle route{};
    uint64_t revision{},stalled_ns{},best_rank{UINT64_MAX};
    double best_distance{},best_detour_distance{},best_waypoint_distance{},best_target_distance{};
    uint32_t best_detour_goal{UINT32_MAX},best_detour_steps{UINT32_MAX},best_waypoint_goal{UINT32_MAX};
    bool target_observed{};
};
// Physical progress monitor shared by combat and work orders. Counts elapsed
// time across oscillating movement states; genuine global, retained-detour,
// or direct-segment improvement resets the deadline, not a nominal state change.
bool actors_route_stalled(const Actors *,ecs::EcsEntity actor,uint64_t dt_ns,uint64_t retry_ns,RouteProgressTracker *);
bool actors_route_progress(const Actors *,ecs::EcsEntity actor,RouteProgress *);
// Bounded physical movement outside an interaction circle: queue staging
// for an active travel order or clearance after completed work. Optional
// second circle must also be left clear (the previous work access), avoiding
// circular waits between closely spaced sources and stores.
ActorStatus actors_leave_access(Actors *,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,
                                float avoid_x=0,float avoid_z=0,float avoid_range=0);
ActorStatus actors_stop(Actors *, ecs::EcsEntity owner, const ecs::EcsEntity *, uint32_t count);
// Advances all live orders by dt. No heap allocations in tick; stale routes
// are rebuilt once before processing. Conservative local conflict rejection
// preserves non-overlap; complete crowd steering is a separate feature.
bool actors_tick(Actors *, float dt, jobs::JobPool *pool = nullptr);
} // namespace veingine::examples::veinbash
