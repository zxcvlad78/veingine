#pragma once
#include "veingine/renderer3d/point_light.hpp"
#include "veingine/schema/schema.hpp"

namespace veingine::renderer3d {
// One portable descriptor bound to RenderComponents::point_light. Position
// belongs to scene::transform_schema, never a second light position field.
// Optional component, no valid implicit zero default: author range/radius.
const schema::Schema &point_light_schema();
}
