#pragma once
#include "simulation/actors/actors.hpp"

namespace veingine::examples::veinbash {
struct Combat;
enum CombatStatus {
    COMBAT_OK, COMBAT_INVALID, COMBAT_OWNER, COMBAT_NO_ATTACK,
    COMBAT_TARGET_LOST, COMBAT_NO_PATH, COMBAT_BLOCKED, COMBAT_LIMIT, COMBAT_INTERRUPTED
};
enum CombatPhase : uint8_t {
    COMBAT_WAITING, COMBAT_PURSUING, COMBAT_STRIKING, COMBAT_COMPLETE, COMBAT_PAUSED
};
// Technical per-order retry memory bound, independent of authored reach.
inline constexpr uint32_t combat_failed_slot_limit=16;
struct CombatTask {
    ecs::EcsEntity owner, target;
    RouteHandle route;
    uint64_t elapsed_ns, retry_ns;
    CombatPhase phase;
    CombatStatus status;
    // Keep progress across alternating travelling/blocked movement states.
    RouteProgressTracker progress{};
    uint32_t reserved_slot{UINT32_MAX};
    // Recently failed physical approach destinations for this target location.
    scene::Vec3 failed_origin{};
    uint64_t failed_revision{};
    uint32_t failed_slots[combat_failed_slot_limit]{};
    uint32_t failed_count{};
    // Actual impacts contributed in the last successful fixed combat tick.
    // Reset even for terminal tasks; not a pending hit or a replay cursor.
    uint64_t committed_hits{};
};
// The caller supplies authoritative visibility for the owner's player. A
// scenario without fog may pass null. No pursuit or damage of unseen targets.
// The callback only reads authoritative state; it must not mutate the world.
using CombatVisible=bool (*)(void *context,ecs::EcsEntity owner,ecs::EcsEntity target);
// Explicit authored movement recovery interval, separate from attack cadence.
// Pass the scenario's positive blocked_retry_ns.
struct DamageCatalog;struct ArmorConfig;struct EconomyDefinitions;struct InventoryLedger;
struct StainRuntime;
// Optional authored catalog is immutable for the match lifetime. Typed
// strike periods must cover at least one actual fixed step; legacy scalar
// attacks retain their original aggregate-per-tick behavior.
bool combat_has_armor(const Combat *); // current wire does not project exact armored item state
bool combat_bind_armor(Combat *,const EconomyDefinitions &,InventoryLedger *,const ArmorConfig &);
Combat *combat_create(World *,Actors *,uint64_t blocked_retry_ns,const DamageCatalog * =nullptr,uint64_t step_ns=0,StainRuntime *stains=nullptr);
void combat_destroy(Combat *);
// Actor-vs-actor attack, owner thread. Valid assignment replaces the combat
// order and stops old movement. The command dispatcher must cancel any previous
// work assignment (without stopping the newly accepted combat order).
CombatStatus combat_assign(Combat *,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity enemy,
                           CombatVisible visible=nullptr,void *context=nullptr);
// Clear only this task; stop only its own route, never a replacement order.
CombatStatus combat_cancel(Combat *,ecs::EcsEntity owner,ecs::EcsEntity actor,bool stop_route=true);
bool combat_retire_dead_actor(Combat *,ecs::EcsEntity);
bool combat_task(const Combat *,ecs::EcsEntity actor,CombatTask *out);
// Advance after fixed actor movement and existing work systems. A strike is
// actual HP damage after the authored stationary in-range work interval;
// stalled access retries at the authored movement recovery interval. Simultaneous hits
// are collected first and applied once per target in deterministic order.
// HP0 stops movement and preserves the ECS entity/inventory for the future
// actual death/corpse lifecycle.
// Optional output is set only after a successful tick: a live target died.
// The match refreshes derived sight after deaths, before dispatching commands.
bool combat_tick(Combat *,uint64_t dt_ns,CombatVisible visible=nullptr,void *context=nullptr,bool *death=nullptr,uint64_t tick=0);
uint32_t combat_death_count(const Combat *);
ecs::EcsEntity combat_death(const Combat *,uint32_t index);
} // namespace veingine::examples::veinbash
