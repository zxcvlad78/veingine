#pragma once
#include "veingine/physics/components.hpp"
#include "veingine/schema/schema.hpp"

namespace veingine::physics {
// Native component reflection: use these exact descriptors in the shared
// Schema Registry / ECSDB; solver cache and backend slots are never serialized.
const schema::Schema &rigid_body_schema();
const schema::Schema &collider_schema();
const schema::Schema &velocity_schema();
const schema::Schema &load_schema();

} // namespace veingine::physics
