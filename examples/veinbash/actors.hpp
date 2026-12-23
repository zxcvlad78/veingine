#pragma once
#include "world.hpp"
#include "veingine/jobs/pool.hpp"

namespace veingine::examples::veinbash {
struct Actors;
struct ActorRuntimeConfig {
    uint32_t max_actors, max_routes;
    size_t max_flow_bytes; // explicit budget per route; max_routes bounds aggregate
    uint64_t estimated_move_cost; // job policy work units per actor
};
struct ActorSpawn {
    ecs::EcsEntity owner;
    uint32_t definition;
    float x, z;
};
enum ActorStatus { ACTORS_OK, ACTORS_INVALID, ACTORS_LIMIT, ACTORS_OCCUPIED, ACTORS_NO_PATH };
struct ActorRuntimeStats {
    uint32_t actors, travelling, moved, blocked, arrived, unreachable;
    size_t scratch_bytes, spatial_bytes, route_bytes, terrain_bytes;
};
// One runtime for one authoritative world. ECS owns all persistent actor state.
// This object owns bounded route caches and reusable spatial/simulation scratch.
// Owner-thread APIs must not overlap ECS structural mutations. A supplied job
// pool must outlive the call; workers only visit the immutable snapshots.
Actors *actors_create(World *, ActorRuntimeConfig);
void actors_destroy(Actors *);
ActorRuntimeStats actors_stats(const Actors *);
// Atomic batch spawn; all positions/owners/definitions/circles checked before
// ECS mutation. Caller provides count output slots, values unchanged on failure.
ActorStatus actors_spawn(Actors *, const ActorSpawn *, uint32_t count, ecs::EcsEntity *out);
// Roll back a just-spawned, still unpublished idle entity after its caller
// failed a transaction. Caller must detach any newly attached empty stock.
// Not a general gameplay despawn/death API.
bool actors_discard_unpublished(Actors *,ecs::EcsEntity);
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
ActorStatus actors_stop(Actors *, ecs::EcsEntity owner, const ecs::EcsEntity *, uint32_t count);
// Advances all live orders by dt. No heap allocations in tick; stale routes
// are rebuilt once before processing. Conservative local conflict rejection
// preserves non-overlap; complete crowd steering is a separate feature.
bool actors_tick(Actors *, float dt, jobs::JobPool *pool = nullptr);
} // namespace veingine::examples::veinbash
