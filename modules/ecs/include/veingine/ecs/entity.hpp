#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {

// types contains only registered archetype components. Spawn zero-initializes
// bytes; bulk spawn is all-or-nothing. Reserve capacity is not population.
EcsStatus ecs_reserve(EcsWorld *world, EcsTypes types, uint32_t capacity);
EcsStatus ecs_spawn(EcsWorld *world, EcsTypes types, EcsEntity *out);
EcsStatus ecs_spawn_many(EcsWorld *world, EcsTypes types, uint32_t count, EcsEntity *out);
EcsStatus ecs_despawn(EcsWorld *world, EcsEntity entity);
bool ecs_alive(const EcsWorld *world, EcsEntity entity);

} // namespace veingine::ecs
