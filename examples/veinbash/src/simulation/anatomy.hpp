#pragma once
#include "content/anatomy.hpp"
#include "simulation/world/world.hpp"
namespace veingine::examples::veinbash {
struct Anatomy;
struct EconomyDefinitions;
struct InventoryLedger;
// Cold resolution against the same ECSDB descriptors used by prefab/save.
// A successful zero-layout configuration needs no allocation.
bool anatomy_configure(World &,const AnatomyConfig &,const EconomyDefinitions &);
// The ledger remains the sole owner of equipment; bind only after logistics setup.
bool anatomy_bind_inventory(World &,InventoryLedger *);
void anatomy_destroy(Anatomy *);
// Neutral factor one for actors without an authored anatomy; NaN for invalid
// state. No string lookup or actor-local allocation at impact time.
double anatomy_attack_scale(const World &,ecs::EcsEntity);
// Apply one deterministically targeted aggregated impact. Global vitality
// is owned exclusively by the existing combat system.
bool anatomy_impact(World &,ecs::EcsEntity,double damage,uint64_t attacker,uint64_t target,uint64_t tick);
// Shared inventory capability predicate: ordinary gear and braces require a
// present region; a replacement requires an authored missing region.
bool anatomy_slot_accepts(const World &,ecs::EcsEntity actor,uint32_t slot,uint32_t resource);
// Cold immutable reference for read-only presentation/inspection. It is
// bound to the exact authoritative Anatomy lifetime, never serialized.
struct AnatomyRegionRef {const Anatomy *owner{};uint32_t layout{UINT32_MAX},part{UINT32_MAX};};
bool anatomy_region_resolve(const World &,uint32_t actor_definition,const char *component,const char *field,AnatomyRegionRef *);
bool anatomy_region_missing(const World &,ecs::EcsEntity actor,AnatomyRegionRef,bool *);
bool anatomy_region_replacement(const World &,uint32_t actor_definition,AnatomyRegionRef,uint32_t slot,uint32_t resource);
// Exact expected prefab composition and normalized local state, checked at
// the cold save/restore boundary; invalid data never publishes a candidate.
bool anatomy_entity_valid(const World &,ecs::EcsEntity);
}
