#pragma once
#include "veingine/schema/schema.hpp"
#include <math.h>
namespace veingine::examples::veinbash {
// Explicit physical inventory capability. Absence means no inventory.
struct InventoryCapacity {uint64_t units;double mass_kg;};
// Physical root has actual sockets, not pooled storage. BodyLift is a
// separate authored force budget in equivalent kilograms; it creates no slots.
struct BodyLift {double max_kg;};
inline bool body_lift_valid(const BodyLift &v){return isfinite(v.max_kg)&&v.max_kg>0;}
// Authored inventory-cell dimensions (not world metres). One footprint is
// the occupied rectangle of one stack of up to max_stack units.
struct StorageGrid {uint32_t width,height;};
struct StorageFootprint {uint64_t max_stack;uint32_t width,height;bool rotatable;};
inline bool storage_grid_valid(const StorageGrid &v){
    return v.width&&v.height&&uint64_t(v.width)*v.height<=UINT32_MAX;
}
inline bool storage_footprint_valid(const StorageFootprint &v){
    return v.max_stack&&storage_grid_valid({v.width,v.height});
}
// Local-space point at which another entity may interact; metres.
struct InteractionAccess {float offset_x,offset_z,range;};
inline bool inventory_capacity_valid(const InventoryCapacity &v){return v.units>0&&isfinite(v.mass_kg)&&v.mass_kg>0;}
inline bool interaction_access_valid(const InteractionAccess &v){return isfinite(v.offset_x)&&isfinite(v.offset_z)&&isfinite(v.range)&&v.range>0;}
extern const schema::Schema inventory_capacity_schema,interaction_access_schema,physical_inventory_schema,body_lift_schema,storage_grid_schema,storage_footprint_schema;
}
