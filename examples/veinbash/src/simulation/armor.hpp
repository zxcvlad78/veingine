#pragma once
#include "simulation/anatomy.hpp"
#include "content/armor.hpp"
namespace veingine::examples::veinbash {
struct ArmorRuntime;
struct InventoryLedger;
// Cold opt-in. Empty author config and no item bindings returns true with
// null runtime; malformed or over-budget profiles fail before deployment.
bool armor_create(World &,const EconomyDefinitions &,InventoryLedger *,const ArmorConfig &,const DamageCatalog &,ArmorRuntime **);
void armor_destroy(ArmorRuntime *);
bool armor_begin(ArmorRuntime *,ecs::EcsEntity target);
bool armor_hit_begin(ArmorRuntime *,AnatomyRegionRef,const AnatomyImpactPlan *plan=nullptr);
// DamageTransmission callback: only staged scratch, no live writes.
bool armor_transmit(void *,uint32_t type,double incident,double *transmitted);
bool armor_hit_end(ArmorRuntime *);
bool armor_preflight(ArmorRuntime *);
// Valid only immediately after preflight and nonstructural anatomy commit;
// publish exact existing Durability payloads, then discard target scratch.
void armor_commit(ArmorRuntime *);
void armor_abort(ArmorRuntime *);
}
