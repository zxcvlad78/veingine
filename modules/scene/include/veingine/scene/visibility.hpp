#pragma once
#include "veingine/scene/transform.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/sparse_view.hpp"
namespace veingine::scene {
struct Visibility {
    bool visible = true;
};
// Absent Visibility means locally visible; hidden ancestors hide descendants.
// Stale handles and cyclic/broken parent chains are not visible.
bool scene_visible(const ecs::EcsWorld *, ecs::EcsEntity, const SceneComponents &);
// Borrow the actual validated dense Parent column for one immutable archetype
// batch. Same lifetime as ecs_batch_column_const: no structural mutation or
// world destruction during use; fields read-only to callers. Sparse payload
// and index are borrowed in the same declared access scope as Parent.
struct VisibilityBatch {
    const ecs::EcsWorld *world;
    const ecs::EcsEntity *entities;
    const Parent *parents;
    ecs::EcsSparseReadView visibility;
    ecs::EcsComponent visibility_component, parent;
    uint32_t count;
};
bool scene_visibility_batch(const ecs::EcsBatch &,const SceneComponents &,VisibilityBatch *);
bool scene_visible_at(const VisibilityBatch &,uint32_t row);
} // namespace veingine::scene
