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
// Atomically register a component bundle and its insertion-time dependencies.
// requiring is an index in descs; required is either an index in the same
// bundle or an already registered world component. Forward local references
// are supported, but cycles/duplicates are rejected. Defaults are copied;
// failure leaves registered IDs, requirements, storage and output unchanged.
struct EcsBundleRequirement {
    uint32_t requiring;
    EcsComponent required;
    bool required_in_bundle;
    const void *default_value;
};
EcsStatus ecs_register_bundle(EcsWorld *,const EcsComponentDesc *descs,uint32_t count,
                             const EcsBundleRequirement *,uint32_t requirement_count,EcsComponent *out);
bool ecs_component_desc(const EcsWorld *, EcsComponent, EcsComponentDesc *out);
// Exact size, alignment and storage check before interpreting typed bytes.
bool ecs_component_matches(const EcsWorld *, EcsComponent, EcsComponentDesc);
// Register an insertion-time dependency before the requiring component has ever
// been inserted. default_value is copied now (null = zero bytes).
// Dependencies are transitive; explicit/existing values win; direct requirements
// beat indirect ones. Duplicate edges and cycles are rejected.
EcsStatus ecs_require(EcsWorld *world, EcsComponent requiring, EcsComponent required,
                      const void *default_value = nullptr);
// Dense row capacity and sparse index pages can be reserved independently.
// A nonempty range reservation commits pages even for a small sparse pool.
EcsStatus ecs_reserve_sparse(EcsWorld *world, EcsComponent component, uint32_t capacity);
EcsStatus ecs_reserve_sparse_range(EcsWorld *world, EcsComponent component, uint32_t first_index,
                                   uint32_t count);
bool ecs_has(const EcsWorld *world, EcsEntity entity, EcsComponent component);

// initial/value may be null to zero-initialize bytes. They must refer to
// caller-owned bytes, not borrowed ECS pointers. Tags have no data.
EcsStatus ecs_add(EcsWorld *world, EcsEntity entity, EcsComponent component, const void *initial);
EcsStatus ecs_remove(EcsWorld *world, EcsEntity entity, EcsComponent component);
// Atomic exact removal of sorted, unique existing component IDs, dense and/or
// sparse. A remaining component's dependency may not be removed. Any failure
// leaves all membership and payload bytes unchanged (capacity may grow).
EcsStatus ecs_remove_many(EcsWorld *,EcsEntity,EcsTypes);
// Atomic exact removal plus insertion of one absent component and its transitive
// requirements. A removed ID cannot be required by a retained or new component.
// Sorted unique removals; caller-owned initial bytes. One final migration; on
// failure all membership and payload bytes remain unchanged (capacity may grow).
EcsStatus ecs_exchange(EcsWorld *,EcsEntity,EcsTypes,EcsComponent added,const void *initial);
// Reserve the exact prospective exchange table, sparse extent and entity
// index pages when needed, without modifying membership or overwriting values. Owner
// thread only; can invalidate borrowed storage. Same validation as exchange.
EcsStatus ecs_reserve_exchange(EcsWorld *,EcsEntity,EcsTypes,EcsComponent added);
EcsStatus ecs_set(EcsWorld *world, EcsEntity entity, EcsComponent component, const void *value);
void *ecs_get(EcsWorld *world, EcsEntity entity, EcsComponent component);
const void *ecs_get_const(const EcsWorld *world, EcsEntity entity, EcsComponent component);

} // namespace veingine::ecs
