#pragma once
#include <stdint.h>
#include "veingine/assets/loader.hpp"
struct lua_State;
namespace veingine::examples::veinbash {
// Fractions use exact millionths, not floating sum tolerances. An authored
// profile partitions one Attack.damage magnitude; absolute amounts are never
// copied into the catalog. These are gameplay damage-equivalent units, not J.
inline constexpr uint32_t damage_share_total=1000000;
struct DamageType {
    char key[128];
    // Independent response factors for vitality, tissue and detachable-joint
    // injury. Each belongs to a different state dimension, not additive energy.
    double vitality,tissue,joint;
    // Optional authored fraction of actual damage that can release tissue fluid.
    double release_tissue{},release_joint{};
};
struct DamageTerm {uint32_t type,share;};
struct DamageProfile {char key[128];const DamageTerm *terms;uint32_t count;};
struct DamageCatalog {
    const DamageType *types{};uint32_t type_count{};
    const DamageProfile *profiles{};uint32_t profile_count{};
};
// Cold validation: sorted stable keys, valid type response, unique sorted
// terms per profile, strictly positive shares totaling exactly one million.
// A wholly empty catalog is the explicit legacy scalar-only configuration.
bool damage_catalog_valid(const DamageCatalog &);
bool damage_type_find(const DamageCatalog &,const char *key,uint32_t *out);
bool damage_profile_find(const DamageCatalog &,const char *key,uint32_t *out);
// Read one authored catalog table inside the caller's protected Lua call.
// Allocations are owned by the source asset arena. Failure raises a Lua error;
// the caller discards the entire staged asset. No publication before success.
void damage_catalog_read(lua_State *,int table,assets::AssetArena *,DamageCatalog *out);
}
