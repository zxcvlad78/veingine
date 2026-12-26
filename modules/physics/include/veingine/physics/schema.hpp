#pragma once
#include "veingine/physics/components.hpp"
#include "veingine/schema/schema.hpp"

namespace veingine::physics {
// Native component reflection: use these exact descriptors in the shared
// Schema Registry / ECSDB; solver cache and backend slots are never serialized.
const schema::Schema &rigid_body_schema();
const schema::Schema &collider_schema();
const schema::Schema &mesh_collider_source_schema();
const schema::Schema &compound_child_schema();
const schema::Schema &velocity_schema();
const schema::Schema &load_schema();
// Reflected physical values only; ConstraintBodies3D is native relation wiring.
const schema::Schema &constraint_schema();
const schema::Schema &rigid_body2d_schema();
const schema::Schema &collider2d_schema();
const schema::Schema &velocity2d_schema();
const schema::Schema &load2d_schema();
const schema::Schema &sensor2d_schema();
const schema::Schema &sensor_schema();
const schema::Schema &ccd_schema();
const schema::Schema &ccd_linear_cast_schema();
const schema::Schema &ccd2d_schema();
const schema::Schema &constraint2d_schema();
const schema::Schema &compound_child2d_schema();
const schema::Schema &polygon2d_schema();
const schema::Schema &chain_collider_source2d_schema();

} // namespace veingine::physics
