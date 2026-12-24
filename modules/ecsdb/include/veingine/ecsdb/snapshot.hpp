#pragma once
#include "veingine/ecsdb/database.hpp"

namespace veingine::ecsdb {
// Portable composition envelope. Stable IDs are external, not ECS handles.
// The caller supplies its authoritative injective ID mapping in ascending ID
// order; the same reflected entity values then produce identical bytes even
// when local entity/component IDs or native layouts differ. No allocations.
struct SnapshotEntity {uint64_t id;ecs::EcsEntity entity;};
struct SnapshotMetadata {uint64_t content_signature,tick;uint32_t entity_count;};
enum SnapshotStatus : uint8_t {SNAPSHOT_OK,SNAPSHOT_INVALID,SNAPSHOT_LIMIT,SNAPSHOT_VISITOR_REJECTED};
// Metadata content_signature is a nonzero caller-defined compatibility value
// covering the authored configuration/content; it is not an authenticity hash.
// Only registered schema values/presence are saved. Unreflected runtime state
// and links are the caller's responsibility. A zero entity count is valid.
// Output buffer may be partially written on failure; *written becomes zero.
// Caller-owned input, output and draft memory may not alias each other.
SnapshotStatus snapshot_encode(const Database *,uint64_t content_signature,uint64_t tick,
                               const SnapshotEntity *,uint32_t count,void *wire,size_t capacity,size_t *written);
// Same canonical envelope for a filtered/read-only projected view. Populate
// receives a reset reusable draft for each row; no world mutation or allocation.
// Row IDs/order are still caller-owned, native handles are never serialized.
using SnapshotPopulate=bool (*)(Draft *,const SnapshotEntity &,void *);
SnapshotStatus snapshot_encode_drafts(Draft *,uint64_t content_signature,uint64_t tick,
    const SnapshotEntity *,uint32_t count,SnapshotPopulate,void *context,void *wire,size_t capacity,size_t *written);
// Decode and validate the ENTIRE immutable byte span against the supplied
// bounded draft before invoking any callback. During the second pass the draft
// is borrowed for this row only; callbacks may spawn into an unpublished
// candidate world, but must not mutate the input span or the registry/draft
// lifetime. Callback failures are not rolled back; the caller must destroy the
// candidate instead of publishing it. Null callback validates only.
// ECS dependency closure, cross-entity reference integrity and game invariants
// require a separate candidate-wide validation before publication. Membership
// from a valid row must not be silently expanded by missing required values. No file I/O or live-world swap.
using SnapshotVisit=bool (*)(uint64_t id,Draft *row,void *context);
SnapshotStatus snapshot_visit(Draft *,const void *wire,size_t size,uint64_t expected_content_signature,
                              uint32_t max_entities,SnapshotVisit,void *context,SnapshotMetadata *out);
}
