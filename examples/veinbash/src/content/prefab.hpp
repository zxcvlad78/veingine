#pragma once
#include "veingine/schema/schema.hpp"
#include "content/economy_capabilities.hpp"
#include "content/mobility.hpp"
namespace veingine::examples::veinbash {
// An immutable authored ECS composition. No category object or copied field
// mirror: each payload exists once and may be shared by multiple catalogs.
// For zero-size tags value is a nonnull presence sentinel (schema address),
// not payload memory. Use the descriptor size before copying any bytes.
struct PrefabComponent {const schema::Schema *schema;const void *value;};
struct PrefabDefinition {const char *id;const PrefabComponent *components;uint32_t component_count;};
struct Identity {char name[128];};
struct MeshAsset {char key[256];};
struct Health {float hp;};
struct Motion {float speed,radius;};
struct Vision {float sight;};
struct Attack {float damage,reach;uint64_t period_ns,impact_ns;};
// Shared, immutable authored source metadata; not copied into every actor.
// Attack.damage is still the sole incident magnitude.
struct AttackDamageProfile {char key[128];};
struct ArmorProfileKey {char key[128];};
struct Appearance {char race[128];float scale_min{1},scale_max{1};};
struct Footprint {float width,depth,foundation_max_height_delta;};
struct ItemMass {float unit_mass;};
// Presence of instance_item means physical individual entities, not commodity stacks.
struct Durability {uint32_t current,maximum;};
extern const schema::Schema identity_schema, mesh_schema, health_schema, motion_schema, vision_schema,
    attack_schema, attack_damage_profile_schema, locomotion_profile_schema, armor_profile_schema, appearance_schema, footprint_schema, item_mass_schema,instance_item_schema,durability_schema,cargo_visible_schema;
const schema::Schema *const *prefab_schemas(uint32_t *count,bool physical_profile=false,bool grid_profile=false);
inline const void *prefab_component(const PrefabDefinition &prefab,const schema::Schema &type){
    for(uint32_t i=0;i<prefab.component_count;++i)if(prefab.components[i].schema==&type)return prefab.components[i].value;
    return nullptr;
}
template<typename T> inline const T *prefab_value(const PrefabDefinition &p,const schema::Schema &s){
    return static_cast<const T *>(prefab_component(p,s));
}
inline const Identity *prefab_identity(const PrefabDefinition &p){return prefab_value<Identity>(p,identity_schema);}
inline const MeshAsset *prefab_mesh_asset(const PrefabDefinition &p){return prefab_value<MeshAsset>(p,mesh_schema);}
inline const Health *prefab_health(const PrefabDefinition &p){return prefab_value<Health>(p,health_schema);}
inline const Motion *prefab_motion(const PrefabDefinition &p){return prefab_value<Motion>(p,motion_schema);}
inline const Vision *prefab_vision(const PrefabDefinition &p){return prefab_value<Vision>(p,vision_schema);}
inline const Attack *prefab_attack(const PrefabDefinition &p){return prefab_value<Attack>(p,attack_schema);}
inline const ArmorProfileKey *prefab_armor_profile(const PrefabDefinition &p){return prefab_value<ArmorProfileKey>(p,armor_profile_schema);}
inline const AttackDamageProfile *prefab_attack_damage_profile(const PrefabDefinition &p){return prefab_value<AttackDamageProfile>(p,attack_damage_profile_schema);}
inline const LocomotionProfileKey *prefab_locomotion_profile(const PrefabDefinition &p){return prefab_value<LocomotionProfileKey>(p,locomotion_profile_schema);}
inline const Appearance *prefab_appearance(const PrefabDefinition &p){return prefab_value<Appearance>(p,appearance_schema);}
inline const Footprint *prefab_footprint(const PrefabDefinition &p){return prefab_value<Footprint>(p,footprint_schema);}
// Authored public carrying-presentation policy, not inventory state.
inline bool prefab_cargo_visible(const PrefabDefinition &p){return prefab_component(p,cargo_visible_schema)!=nullptr;}
inline bool prefab_instance_item(const PrefabDefinition &p){return prefab_component(p,instance_item_schema)!=nullptr;}
inline const Durability *prefab_durability(const PrefabDefinition &p){return prefab_value<Durability>(p,durability_schema);}
inline const ItemMass *prefab_item_mass(const PrefabDefinition &p){return prefab_value<ItemMass>(p,item_mass_schema);}
inline const InventoryCapacity *prefab_inventory_capacity(const PrefabDefinition &p){return prefab_value<InventoryCapacity>(p,inventory_capacity_schema);}
inline bool prefab_physical_inventory(const PrefabDefinition &p){return prefab_component(p,physical_inventory_schema)!=nullptr;}
inline const StorageGrid *prefab_storage_grid(const PrefabDefinition &p){return prefab_value<StorageGrid>(p,storage_grid_schema);}
inline const StorageFootprint *prefab_storage_footprint(const PrefabDefinition &p){return prefab_value<StorageFootprint>(p,storage_footprint_schema);}
inline const BodyLift *prefab_body_lift(const PrefabDefinition &p){return prefab_value<BodyLift>(p,body_lift_schema);}
inline const InteractionAccess *prefab_interaction_access(const PrefabDefinition &p){return prefab_value<InteractionAccess>(p,interaction_access_schema);}
// A physical inventory instance may carry its own storage or condition, but
// cannot also be a simulated body, structure, or combat/vision source.
inline bool prefab_passive_instance(const PrefabDefinition &p){
    return prefab_instance_item(p)&&prefab_item_mass(p)&&!prefab_motion(p)&&!prefab_footprint(p)&&
           !prefab_health(p)&&!prefab_attack(p)&&!prefab_vision(p)&&!prefab_physical_inventory(p)&&!prefab_body_lift(p);
}
// Required component capabilities are checked at authoring; optional ones
// remain absent. Scalar queries express neutral gameplay where absence is legal.
inline const char *prefab_name(const PrefabDefinition &p){const auto *v=prefab_identity(p);return v?v->name:p.id;}
inline const char *prefab_mesh(const PrefabDefinition &p){const auto *v=prefab_mesh_asset(p);return v?v->key:nullptr;}
inline float prefab_hp(const PrefabDefinition &p){const auto *v=prefab_health(p);return v?v->hp:0.f;}
inline float prefab_speed(const PrefabDefinition &p){return prefab_motion(p)->speed;}
inline float prefab_radius(const PrefabDefinition &p){return prefab_motion(p)->radius;}
inline float prefab_sight(const PrefabDefinition &p){const auto *v=prefab_vision(p);return v?v->sight:0.f;}
inline float prefab_attack_damage(const PrefabDefinition &p){const auto *a=prefab_attack(p);return a?a->damage:0.f;}
inline float prefab_attack_reach(const PrefabDefinition &p){const auto *a=prefab_attack(p);return a?a->reach:0.f;}
inline uint64_t prefab_attack_period_ns(const PrefabDefinition &p){const auto *a=prefab_attack(p);return a?a->period_ns:0;}
inline uint64_t prefab_attack_impact_ns(const PrefabDefinition &p){const auto *a=prefab_attack(p);return a?a->impact_ns:0;}
inline float prefab_scale_min(const PrefabDefinition &p){const auto *a=prefab_appearance(p);return a?a->scale_min:1.f;}
inline float prefab_scale_max(const PrefabDefinition &p){const auto *a=prefab_appearance(p);return a?a->scale_max:1.f;}
inline const char *prefab_race(const PrefabDefinition &p){const auto *a=prefab_appearance(p);return a?a->race:nullptr;}
inline float prefab_width(const PrefabDefinition &p){return prefab_footprint(p)->width;}
inline float prefab_depth(const PrefabDefinition &p){return prefab_footprint(p)->depth;}
inline float prefab_foundation_max_height_delta(const PrefabDefinition &p){return prefab_footprint(p)->foundation_max_height_delta;}
inline float prefab_unit_mass(const PrefabDefinition &p){return prefab_item_mass(p)->unit_mass;}
}
