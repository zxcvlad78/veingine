#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {

struct EcsConfig {
    uint32_t max_entities;
    uint32_t max_components; // Configured limit, not a signature width.
    uint32_t max_archetypes; // Includes empty archetype.
};
struct EcsStats {
    uint32_t entities;
    uint32_t components;
    uint32_t archetypes;
    size_t allocated_bytes; // Requested storage, not allocator overhead/RSS.
};
EcsWorld *ecs_create(EcsConfig config);
void ecs_destroy(EcsWorld *world);
EcsStats ecs_stats(const EcsWorld *world);

} // namespace veingine::ecs
