#pragma once
#include "content/anatomy.hpp"
#include "simulation/world/world.hpp"
namespace veingine::examples::veinbash {
struct Anatomy;
struct EconomyDefinitions;
struct InventoryLedger;
struct StainContent;
// Cold resolution against the same ECSDB descriptors used by prefab/save.
// A successful zero-layout configuration needs no allocation.
bool anatomy_configure(World &,const AnatomyConfig &,const EconomyDefinitions &,const StainContent *stains=nullptr);
// The ledger remains the sole owner of equipment; bind only after logistics setup.
bool anatomy_bind_inventory(World &,InventoryLedger *,const EconomyDefinitions &);
void anatomy_destroy(Anatomy *);
// Neutral factor one for actors without an authored anatomy; NaN for invalid
// state. No string lookup or actor-local allocation at impact time.
double anatomy_attack_scale(const World &,ecs::EcsEntity);
// V2 authored gait contribution; no anatomy or no locomotor weight is neutral.
bool anatomy_locomotion_authored(const World &,const PrefabDefinition &);
double anatomy_locomotion_scale(const World &,ecs::EcsEntity);
// Compatibility kernel for direct nonfatal untyped regional damage. V2
// untyped damage impairs tissue only; joint damage requires explicit units.
bool anatomy_impact(World &,ecs::EcsEntity,double damage,uint64_t attacker,uint64_t target,uint64_t tick);
// Shared inventory capability predicate: ordinary gear and braces require a
// present region; a replacement requires an authored missing region.
bool anatomy_slot_accepts(const World &,ecs::EcsEntity actor,uint32_t slot,uint32_t resource);
// Active use requires an authored, present, functional chain, independent
// of passive attachment. An actor without anatomy has neutral capability.
bool anatomy_slot_functional(const World &,ecs::EcsEntity actor,uint32_t slot);
// An authored slot whose supporting region or ancestor can be lost.
// Independent of current tissue state; used for custody admission.
bool anatomy_slot_detachable(const World &,ecs::EcsEntity actor,uint32_t slot);
// Cold immutable reference for read-only presentation/inspection. It is
// bound to the exact authoritative Anatomy lifetime, never serialized.
struct AnatomyRegionRef {const Anatomy *owner{};uint32_t layout{UINT32_MAX},part{UINT32_MAX};};
bool anatomy_region_resolve(const World &,uint32_t actor_definition,const char *component,const char *field,AnatomyRegionRef *);
// Effective attachment is derived, never another stored status component.
// A child of a missing node is absent, but its own joint was not newly cut.
enum AnatomyRegionState : uint8_t {ANATOMY_PRESENT,ANATOMY_CUT_BOUNDARY,ANATOMY_ANCESTOR_MISSING};
bool anatomy_region_state(const World &,ecs::EcsEntity actor,AnatomyRegionRef,AnatomyRegionState *);
struct AnatomyRegionInfo {uint32_t author_version;bool detachable;};
// Armor is either independently anchored or on an exact detachable physical
// slot. An item mapped to biological support/replacement cannot be armor.
bool anatomy_armor_anchor(const World &,uint32_t actor_definition,AnatomyRegionRef,uint32_t slot,uint32_t resource);
bool anatomy_region_info(const World &,AnatomyRegionRef,AnatomyRegionInfo *);
// One bounded owner-thread target transaction reuses world scratch. Begin
// succeeds with an empty handle for actors without anatomy. Selection sees
// prior staged hits, never targets absent parts. A missing selection is valid
// for exhausted legacy layouts. Explicit tissue and joint damage are separate
// damage-equivalent quantities. The caller owns global vitality and must
// retire fatal targets before committing this same target batch.
struct AnatomyImpactPlan {const Anatomy *owner{};ecs::EcsEntity actor{};uint64_t token{};};
bool anatomy_plan_begin(World &,ecs::EcsEntity actor,AnatomyImpactPlan *);
bool anatomy_plan_region_state(const World &,const AnatomyImpactPlan &,AnatomyRegionRef,AnatomyRegionState *);
bool anatomy_plan_select(const World &,const AnatomyImpactPlan &,uint64_t attacker,uint64_t target,uint64_t tick,AnatomyRegionRef *);
struct AnatomyInjury {uint32_t fluid{UINT32_MAX};double tissue_applied{},ul_per_tissue{};uint32_t cut_ul{};bool direct_cut{};};
// Optional outcome is staged actual clipped tissue change and this region's
// own newly severed joint; absent descendants never report additional cuts.
bool anatomy_plan_injure(World &,const AnatomyImpactPlan &,AnatomyRegionRef,double tissue_damage,double joint_damage,AnatomyInjury *out=nullptr);
bool anatomy_plan_preflight(World &,const AnatomyImpactPlan &,bool *fatal);
bool anatomy_plan_commit(World &,const AnatomyImpactPlan &);
bool anatomy_plan_abort(World &,const AnatomyImpactPlan &);
bool anatomy_region_replacement(const World &,uint32_t actor_definition,AnatomyRegionRef,uint32_t slot,uint32_t resource);
// Exact expected prefab composition and normalized local state, checked at
// the cold save/restore boundary; invalid data never publishes a candidate.
bool anatomy_entity_valid(const World &,ecs::EcsEntity);
}
