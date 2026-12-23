#pragma once
#include "veingine/scene/transform.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::scene {
// Single native transform reflection used by authoring, ECSDB and replication.
// Local ECS Parent handles are deliberately not reflected as portable values;
// external documents/network must resolve their own stable entity identity.
const schema::Schema &transform_schema();
} // namespace veingine::scene
