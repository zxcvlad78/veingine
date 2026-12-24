#pragma once
#include "simulation/combat.hpp"
#include "simulation/damage.hpp"
namespace veingine::examples::veinbash {
struct ArmorRuntime;
struct CombatHit {ecs::EcsEntity target;uint64_t target_priority,attacker_priority;double damage;uint32_t profile{UINT32_MAX};};
struct Combat {
    World *world;
    Actors *actors;
    ecs::EcsComponent task;
    // At most one accumulated impact per attacking entity per fixed tick.
    CombatHit *hits;
    uint32_t hit_count,hit_capacity,death_count;
    uint64_t blocked_retry_ns;
    DamageCatalog damage{};uint32_t *profiles_by_prefab{};uint64_t typed_step_ns{};StainRuntime *stains{};ArmorRuntime *armor{};
};
namespace combat_detail {
const Owner *actor(const Combat *,ecs::EcsEntity);
const scene::Transform *position(const Combat *,ecs::EcsEntity);
bool valid_attack(const Attack *);
double reach(const Combat *,ecs::EcsEntity,ecs::EcsEntity,const Attack &);
bool within_strike(const TerrainMap *,scene::Vec3,scene::Vec3,double);
}
}
