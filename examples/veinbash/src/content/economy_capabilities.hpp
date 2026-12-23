#pragma once
#include "veingine/schema/schema.hpp"
#include <math.h>
namespace veingine::examples::veinbash {
// Explicit physical inventory capability. Absence means no inventory.
struct InventoryCapacity {uint64_t units;double mass_kg;};
// Local-space point at which another entity may interact; metres.
struct InteractionAccess {float offset_x,offset_z,range;};
inline bool inventory_capacity_valid(const InventoryCapacity &v){return v.units>0&&isfinite(v.mass_kg)&&v.mass_kg>0;}
inline bool interaction_access_valid(const InteractionAccess &v){return isfinite(v.offset_x)&&isfinite(v.offset_z)&&isfinite(v.range)&&v.range>0;}
extern const schema::Schema inventory_capacity_schema,interaction_access_schema;
}
