#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {

// Types are sorted registered IDs (archetype and sparse). Explicit types are
// zero-initialized; missing required components use their registered defaults.
// Bulk spawn is all-or-nothing. Reserve includes dependencies, not sparse pages.
EcsStatus ecs_reserve(EcsWorld *world, EcsTypes types, uint32_t capacity);
EcsStatus ecs_spawn(EcsWorld *world, EcsTypes types, EcsEntity *out);
EcsStatus ecs_spawn_many(EcsWorld *world, EcsTypes types, uint32_t count, EcsEntity *out);
// Same composition and caller-owned initial value per explicitly requested
// type for every new row. Values correspond to types.ids; null means zero.
// ECS requirements supply defaults for implicit types. No post-spawn lookup
// or extra initialization pass; value buffers must not alias ECS storage.
// Optional trusted, pure preflight checks actual resolved initial values once
// per component, including implicit requirements; null means zero default.
// It must not reenter/mutate the world. False or a C++ exception rejects
// the preflight before table/sparse reservation or entity publication.
using EcsInitialCheck=bool (*)(EcsComponent,const void *,void *);
// Identical composition/initial validation to spawn, but only reserves the
// native table and sparse capacity. No entity, generation or initial bytes
// are published. A zero capacity still registers the exact table signature.
EcsStatus ecs_reserve_values(EcsWorld *,EcsTypes,const void *const *values,uint32_t capacity,
                             EcsInitialCheck check=nullptr,void *context=nullptr);
EcsStatus ecs_spawn_many_values(EcsWorld *,EcsTypes,const void *const *values,uint32_t count,EcsEntity *out,
                                EcsInitialCheck check=nullptr,void *context=nullptr);
EcsStatus ecs_despawn(EcsWorld *world, EcsEntity entity);
bool ecs_alive(const EcsWorld *world, EcsEntity entity);
// Copy the actual dense and sparse component IDs, in unspecified order.
// No allocations or borrowed storage. On failure count is zero; scratch
// may have been written. ECS_LIMIT means insufficient capacity, candidate
// traversal budget (dense types plus active sparse pools), or a checked
// access scope (use declared component queries in that scope).
EcsStatus ecs_entity_components(const EcsWorld *,EcsEntity,EcsComponent *scratch,
                                uint32_t capacity,uint32_t max_candidates,uint32_t *count);

} // namespace veingine::ecs
