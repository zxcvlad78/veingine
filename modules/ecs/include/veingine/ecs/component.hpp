#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {

enum EcsStorage { ECS_ARCHETYPE, ECS_SPARSE };
struct EcsComponentDesc {
    size_t size;
    size_t alignment; // Nonzero power of two; tags use {0, 1, storage}.
    EcsStorage storage;
};
EcsStatus ecs_register(EcsWorld *world, EcsComponentDesc desc, EcsComponent *out);
bool ecs_component_desc(const EcsWorld *, EcsComponent, EcsComponentDesc *out);
// Exact size, alignment and storage check before interpreting typed bytes.
bool ecs_component_matches(const EcsWorld *, EcsComponent, EcsComponentDesc);
// Register an insertion-time dependency before the requiring component has ever
// been inserted. default_value is copied now (null = zero bytes).
// Dependencies are transitive; explicit/existing values win; direct requirements
// beat indirect ones. Duplicate edges and cycles are rejected.
EcsStatus ecs_require(EcsWorld *world, EcsComponent requiring, EcsComponent required,
                      const void *default_value = nullptr);
// Dense capacity and sparse index pages can be reserved independently.
EcsStatus ecs_reserve_sparse(EcsWorld *world, EcsComponent component, uint32_t capacity);
EcsStatus ecs_reserve_sparse_range(EcsWorld *world, EcsComponent component, uint32_t first_index,
                                   uint32_t count);
bool ecs_has(const EcsWorld *world, EcsEntity entity, EcsComponent component);

// initial/value may be null to zero-initialize bytes. They must refer to
// caller-owned bytes, not borrowed ECS pointers. Tags have no data.
EcsStatus ecs_add(EcsWorld *world, EcsEntity entity, EcsComponent component, const void *initial);
EcsStatus ecs_remove(EcsWorld *world, EcsEntity entity, EcsComponent component);
EcsStatus ecs_set(EcsWorld *world, EcsEntity entity, EcsComponent component, const void *value);
void *ecs_get(EcsWorld *world, EcsEntity entity, EcsComponent component);
const void *ecs_get_const(const EcsWorld *world, EcsEntity entity, EcsComponent component);

} // namespace veingine::ecs
