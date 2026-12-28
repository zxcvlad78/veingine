#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {

// Two direct sparse predicates cover common queries without a signature-width
// limit. More predicates use the original borrowed type-list traversal.
inline constexpr uint32_t query_inline_sparse_terms=2;
struct EcsQuery {
    EcsWorld *world;
    uint64_t version;
    EcsTypes required, excluded;
    // A sparse-driven cursor does not advance through table rows. Reuse
    // those two counters for an allocation-free table predicate cache.
    union { uint32_t archetype; uint32_t checked_tables; };
    union { uint32_t row; uint32_t matching_tables; };
    uint32_t sparse_driver, offset;
    uint32_t cached_table;
    bool cached_match;
    uint8_t sparse_required_count,sparse_excluded_count; // non-driver requirements and nonempty exclusions; >inline means fallback
    uint8_t table_terms; // derived presence of dense required/excluded predicates, in existing padding
    EcsComponent sparse_required_ids[query_inline_sparse_terms];
    EcsComponent sparse_excluded_ids[query_inline_sparse_terms];
};
struct EcsBatch {
    const EcsEntity *entities;
    uint32_t count;
    EcsWorld *world;
    uint64_t version;
    uint32_t archetype, row, sparse_driver; // UINT32_MAX means archetype storage.
};
// The type arrays must remain immutable and alive until iteration ends.
// Cursor/batch fields are read-only to callers.
// Structural mutations, registration and capacity changes invalidate query,
// batches and borrowed data. Setting existing values is not structural.
// Do not use any of these after destroying their owner world.
EcsStatus ecs_query_begin(EcsWorld *world, EcsTypes required, EcsTypes excluded, EcsQuery *out);
EcsStatus ecs_query_next(EcsQuery *query, EcsBatch *out);
// Values contiguous with returned stride. A pure single-required-sparse
// query exposes its dense pool; mixed sparse queries emit singleton table rows.
// Missing, tag, noncontiguous or stale columns return nullptr.
// Mutable access requires a declared Write in a checked schedule.
void *ecs_batch_column(const EcsBatch *batch, EcsComponent component, size_t *stride);
// Read-only column access also for checked Read declarations.
const void *ecs_batch_column_const(const EcsBatch *batch,EcsComponent component,size_t *stride);

} // namespace veingine::ecs
