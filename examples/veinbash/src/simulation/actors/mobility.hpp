#pragma once
#include "simulation/world/world.hpp"
#include "content/mobility.hpp"
namespace veingine::examples::veinbash {
struct InventoryLedger;
// Native derived cache, absent for legacy prefabs; never an ECSDB value.
// Motion.speed is the sole authored/native base speed.
struct EffectiveMotion {float speed;};
struct MobilityStats {size_t allocated_bytes;uint64_t recomputed;uint32_t dirty;};
bool mobility_configure(World &,const LocomotionConfig &);
void mobility_destroy(Mobility *);
bool mobility_bind_inventory(World &,InventoryLedger *);
// Cold spawn/restore composition: UINT32_MAX for a non-profiled prefab.
ecs::EcsComponent mobility_component_for(const World &,const PrefabDefinition &);
// Mark only after successful native mutations. No allocations or failure path;
// coalesces by live entity index even if a generation is retired/replaced.
void mobility_mark_dirty(World &,ecs::EcsEntity);
// Owner-thread publication boundary, not a population-wide update.
bool mobility_flush(World &);
MobilityStats mobility_stats(const World &);
float world_effective_speed(const World &,ecs::EcsEntity);
bool mobility_immobile(const World &,ecs::EcsEntity);
}
