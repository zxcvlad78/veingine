#include "content/prefab.hpp"
#include "content/text.hpp"
#include "content/lua_read.hpp"
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
template<typename T> const T &value(const void *p){return *static_cast<const T *>(p);}
bool identity_valid(const void *p){return text_valid(value<Identity>(p).name,strlen(value<Identity>(p).name));}
bool mesh_valid(const void *p){return path_valid(value<MeshAsset>(p).key,strlen(value<MeshAsset>(p).key));}
bool health_valid(const void *p){return value<Health>(p).hp>=0;}
bool motion_valid(const void *p){const auto &v=value<Motion>(p);return v.speed>=0&&v.radius>0;}
bool vision_valid(const void *p){return value<Vision>(p).sight>=0;}
bool attack_valid(const void *p){const auto &v=value<Attack>(p);return v.damage>0&&v.reach>0&&v.period_ns&&v.impact_ns&&v.impact_ns<=v.period_ns;}
bool armor_profile_valid(const void *p){const auto &v=value<ArmorProfileKey>(p);return lua_read::key_valid(v.key,strlen(v.key));}
bool damage_profile_valid(const void *p){const auto &v=value<AttackDamageProfile>(p);return lua_read::key_valid(v.key,strlen(v.key));}
bool locomotion_profile_valid(const void *p){const auto &v=value<LocomotionProfileKey>(p);return lua_read::key_valid(v.key,strlen(v.key));}
bool appearance_valid(const void *p){const auto &v=value<Appearance>(p);return lua_read::key_valid(v.race,strlen(v.race))&&v.scale_min>0&&v.scale_min<=v.scale_max;}
bool footprint_valid(const void *p){const auto &v=value<Footprint>(p);return v.width>0&&v.depth>0&&v.foundation_max_height_delta>=0;}
bool item_mass_valid(const void *p){return value<ItemMass>(p).unit_mass>0;}
bool durability_valid(const void *p){const auto &v=value<Durability>(p);return v.maximum&&v.current<=v.maximum;}
bool capacity_validate(const void *p){return inventory_capacity_valid(value<InventoryCapacity>(p));}
bool lift_validate(const void *p){return body_lift_valid(value<BodyLift>(p));}
bool grid_validate(const void *p){return storage_grid_valid(value<StorageGrid>(p));}
bool storage_footprint_validate(const void *p){return storage_footprint_valid(value<StorageFootprint>(p));}
bool access_validate(const void *p){return interaction_access_valid(value<InteractionAccess>(p));}
#define FIELD(T,F,K) {#F,#F,PropertyType::K,offsetof(T,F),0}
#define TEXT(T,F) {#F,#F,PropertyType::text,offsetof(T,F),sizeof(T::F)}
const Property identity_fields[]{TEXT(Identity,name)};
const Property mesh_fields[]{TEXT(MeshAsset,key)};
const Property health_fields[]{FIELD(Health,hp,f32)};
const Property motion_fields[]{FIELD(Motion,speed,f32),FIELD(Motion,radius,f32)};
const Property vision_fields[]{FIELD(Vision,sight,f32)};
const Property attack_fields[]{FIELD(Attack,damage,f32),FIELD(Attack,reach,f32),FIELD(Attack,period_ns,u64),FIELD(Attack,impact_ns,u64)};
const Property armor_profile_fields[]{TEXT(ArmorProfileKey,key)};
const Property damage_profile_fields[]{TEXT(AttackDamageProfile,key)};
const Property locomotion_profile_fields[]{TEXT(LocomotionProfileKey,key)};
const Property appearance_fields[]{TEXT(Appearance,race),FIELD(Appearance,scale_min,f32),FIELD(Appearance,scale_max,f32)};
const Property footprint_fields[]{FIELD(Footprint,width,f32),FIELD(Footprint,depth,f32),FIELD(Footprint,foundation_max_height_delta,f32)};
const Property mass_fields[]{FIELD(ItemMass,unit_mass,f32)};
const Property durability_fields[]{FIELD(Durability,current,u32),FIELD(Durability,maximum,u32)};
const Property inventory_capacity_fields[]{FIELD(InventoryCapacity,units,u64),FIELD(InventoryCapacity,mass_kg,f64)};
const Property body_lift_fields[]{FIELD(BodyLift,max_kg,f64)};
const Property storage_grid_fields[]{FIELD(StorageGrid,width,u32),FIELD(StorageGrid,height,u32)};
const Property storage_footprint_fields[]{FIELD(StorageFootprint,max_stack,u64),FIELD(StorageFootprint,width,u32),FIELD(StorageFootprint,height,u32),FIELD(StorageFootprint,rotatable,boolean)};
const Property interaction_access_fields[]{FIELD(InteractionAccess,offset_x,f32),FIELD(InteractionAccess,offset_z,f32),FIELD(InteractionAccess,range,f32)};
#undef FIELD
#undef TEXT
template<typename T,size_t N> constexpr schema::Schema describe(const char *key,const Property (&fields)[N],bool(*validate)(const void *)){
    return {key,key,fields,nullptr,{sizeof(T),alignof(T),ecs::ECS_ARCHETYPE},uint32_t(N),false,validate};
}
}
const schema::Schema identity_schema=describe<Identity>("identity",identity_fields,identity_valid);
const schema::Schema mesh_schema=describe<MeshAsset>("mesh",mesh_fields,mesh_valid);
const schema::Schema health_schema=describe<Health>("health",health_fields,health_valid);
const schema::Schema motion_schema=describe<Motion>("motion",motion_fields,motion_valid);
const schema::Schema vision_schema=describe<Vision>("vision",vision_fields,vision_valid);
const schema::Schema attack_schema=describe<Attack>("attack",attack_fields,attack_valid);
const schema::Schema armor_profile_schema=describe<ArmorProfileKey>("armor_profile",armor_profile_fields,armor_profile_valid);
const schema::Schema attack_damage_profile_schema=describe<AttackDamageProfile>("attack_damage_profile",damage_profile_fields,damage_profile_valid);
const schema::Schema locomotion_profile_schema=describe<LocomotionProfileKey>("locomotion_profile",locomotion_profile_fields,locomotion_profile_valid);
const schema::Schema appearance_schema=describe<Appearance>("appearance",appearance_fields,appearance_valid);
const schema::Schema footprint_schema=describe<Footprint>("footprint",footprint_fields,footprint_valid);
const schema::Schema item_mass_schema=describe<ItemMass>("item_mass",mass_fields,item_mass_valid);
const schema::Schema cargo_visible_schema{"cargo_visible","cargo_visible",nullptr,nullptr,{0,1,ecs::ECS_ARCHETYPE},0,false};
const schema::Schema instance_item_schema{"instance_item","instance_item",nullptr,nullptr,{0,1,ecs::ECS_ARCHETYPE},0,false};
const schema::Schema durability_schema=describe<Durability>("durability",durability_fields,durability_valid);
const schema::Schema inventory_capacity_schema=describe<InventoryCapacity>("inventory_capacity",inventory_capacity_fields,capacity_validate);
const schema::Schema interaction_access_schema=describe<InteractionAccess>("interaction_access",interaction_access_fields,access_validate);
const schema::Schema physical_inventory_schema{"physical_inventory","Physical inventory",nullptr,nullptr,{0,1,ecs::ECS_ARCHETYPE},0,false};
const schema::Schema body_lift_schema=describe<BodyLift>("body_lift",body_lift_fields,lift_validate);
const schema::Schema storage_grid_schema=describe<StorageGrid>("storage_grid",storage_grid_fields,grid_validate);
const schema::Schema storage_footprint_schema=describe<StorageFootprint>("storage_footprint",storage_footprint_fields,storage_footprint_validate);
const schema::Schema *const *prefab_schemas(uint32_t *count,bool physical_profile,bool grid_profile){
    static const schema::Schema *const list[]{&identity_schema,&mesh_schema,&health_schema,&motion_schema,&vision_schema,&attack_schema,&attack_damage_profile_schema,&appearance_schema,&footprint_schema,&item_mass_schema,&instance_item_schema,&durability_schema,&cargo_visible_schema,&inventory_capacity_schema,&interaction_access_schema,&locomotion_profile_schema,&armor_profile_schema,&physical_inventory_schema,&body_lift_schema,&storage_grid_schema,&storage_footprint_schema};
    // Legacy registry prefix and ordering are unchanged.
    if(count)*count=uint32_t(sizeof(list)/sizeof(*list))-(physical_profile?(grid_profile?0u:2u):4u);
    return list;
}
}
