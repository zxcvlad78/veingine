#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine {

struct EcsWorld;
struct EcsEntity {
    uint32_t index, generation;
};
using EcsComponent = uint32_t;
// Sorted, unique registered component IDs. No machine-word type limit.
// A query borrows these immutable arrays until it finishes or becomes stale.
struct EcsTypes {
    const EcsComponent *ids;
    uint32_t count;
};

enum EcsStorage { ECS_ARCHETYPE, ECS_SPARSE };
enum EcsStatus { ECS_OK, ECS_INVALID, ECS_LIMIT, ECS_MEMORY, ECS_EXISTS, ECS_NOT_FOUND, ECS_END, ECS_STALE };

struct EcsConfig {
    uint32_t max_entities;
    uint32_t max_components; // Configured limit, not a signature width.
    uint32_t max_archetypes; // Includes empty archetype.
};
struct EcsComponentDesc {
    size_t size;
    size_t alignment; // Nonzero power of two; tags use {0, 1, storage}.
    EcsStorage storage;
};
struct EcsStats {
    uint32_t entities;
    uint32_t components;
    uint32_t archetypes;
    size_t allocated_bytes; // Requested storage, not allocator overhead/RSS.
};
struct EcsQuery {
    EcsWorld *world;
    uint64_t version;
    EcsTypes required, excluded;
    uint32_t archetype, row, sparse_driver, offset;
    uint32_t cached_table;
    bool cached_match, sparse_excluded, sparse_filtered;
};
struct EcsBatch {
    const EcsEntity *entities;
    uint32_t count;
    EcsWorld *world;
    uint64_t version;
    uint32_t archetype, row, sparse_driver; // UINT32_MAX means archetype storage.
};

EcsWorld *ecs_create(EcsConfig config);
void ecs_destroy(EcsWorld *world);
EcsStatus ecs_register(EcsWorld *world, EcsComponentDesc desc, EcsComponent *out);
EcsStats ecs_stats(const EcsWorld *world);

// types contains only registered archetype components. Spawn zero-initializes
// bytes; bulk spawn is all-or-nothing. Reserve capacity is not population.
EcsStatus ecs_reserve(EcsWorld *world, EcsTypes types, uint32_t capacity);
// Dense capacity and sparse index pages can be reserved independently.
EcsStatus ecs_reserve_sparse(EcsWorld *world, EcsComponent component, uint32_t capacity);
EcsStatus ecs_reserve_sparse_range(EcsWorld *world, EcsComponent component, uint32_t first_index,
                                   uint32_t count);
EcsStatus ecs_spawn(EcsWorld *world, EcsTypes types, EcsEntity *out);
EcsStatus ecs_spawn_many(EcsWorld *world, EcsTypes types, uint32_t count, EcsEntity *out);
EcsStatus ecs_despawn(EcsWorld *world, EcsEntity entity);
bool ecs_alive(const EcsWorld *world, EcsEntity entity);
bool ecs_has(const EcsWorld *world, EcsEntity entity, EcsComponent component);

// initial/value may be null to zero-initialize bytes. They must refer to
// caller-owned bytes, not borrowed ECS pointers. Tags have no data.
EcsStatus ecs_add(EcsWorld *world, EcsEntity entity, EcsComponent component, const void *initial);
EcsStatus ecs_remove(EcsWorld *world, EcsEntity entity, EcsComponent component);
EcsStatus ecs_set(EcsWorld *world, EcsEntity entity, EcsComponent component, const void *value);
void *ecs_get(EcsWorld *world, EcsEntity entity, EcsComponent component);
const void *ecs_get_const(const EcsWorld *world, EcsEntity entity, EcsComponent component);

// Structural mutations, registration and capacity changes invalidate query,
// batches and borrowed data. Setting existing values is not structural.
// Do not use any of these after destroying their owner world.
EcsStatus ecs_query_begin(EcsWorld *world, EcsTypes required, EcsTypes excluded, EcsQuery *out);
EcsStatus ecs_query_next(EcsQuery *query, EcsBatch *out);
// Values contiguous with returned stride. A pure single-required-sparse
// query exposes its dense pool; mixed sparse queries emit singleton table rows.
// Missing, tag, noncontiguous or stale columns return nullptr.
void *ecs_batch_column(const EcsBatch *batch, EcsComponent component, size_t *stride);

} // namespace veingine
