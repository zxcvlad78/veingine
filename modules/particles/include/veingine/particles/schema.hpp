#pragma once
#include "veingine/particles/components.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::particles {
// Bind the authored emitter to its actual registered ECS component.
const schema::Schema &emitter_schema();
}
