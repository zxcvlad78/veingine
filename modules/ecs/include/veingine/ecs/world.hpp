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
// Immutable creation limits; zero configuration for null.
EcsConfig ecs_config(const EcsWorld *world);
EcsStats ecs_stats(const EcsWorld *world);
// Constant-time live count; no storage/registry accounting scan.
uint32_t ecs_entity_count(const EcsWorld *world);
// Reusable handles, excluding permanently retired generations. Constant time.
uint32_t ecs_available_entities(const EcsWorld *world);
// Owner-thread barrier around concurrent nonstructural component access.
// All structural mutation APIs reject the operation while locked. The owner
// must join workers before unlocking. Disjoint component access is the caller's
// responsibility. Never destroy the world while a lock is held.
bool ecs_lock_structure(EcsWorld *world);
void ecs_unlock_structure(EcsWorld *world);
// Exclusive owner-thread read phase. Structural mutations and acquisition of
// writable component/column values fail until the matching unlock. Existing
// borrowed writable pointers must not be used; this is not a security sandbox.
// Do not overlap with workers, checked scheduler scopes or another barrier.
bool ecs_lock_read(EcsWorld *world);
void ecs_unlock_read(EcsWorld *world);

} // namespace veingine::ecs
