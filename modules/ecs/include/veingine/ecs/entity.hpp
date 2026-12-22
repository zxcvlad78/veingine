#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {

// Types are sorted registered IDs (archetype and sparse). Explicit types are
// zero-initialized; missing required components use their registered defaults.
// Bulk spawn is all-or-nothing. Reserve includes dependencies, not sparse pages.
EcsStatus ecs_reserve(EcsWorld *world, EcsTypes types, uint32_t capacity);
EcsStatus ecs_spawn(EcsWorld *world, EcsTypes types, EcsEntity *out);
EcsStatus ecs_spawn_many(EcsWorld *world, EcsTypes types, uint32_t count, EcsEntity *out);
EcsStatus ecs_despawn(EcsWorld *world, EcsEntity entity);
bool ecs_alive(const EcsWorld *world, EcsEntity entity);

} // namespace veingine::ecs
