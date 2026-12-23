#pragma once
#include "veingine/scene/transform.hpp"
namespace veingine::scene {
struct Visibility {
    bool visible = true;
};
// Absent Visibility means locally visible; hidden ancestors hide descendants.
// Stale handles and cyclic/broken parent chains are not visible.
bool scene_visible(const ecs::EcsWorld *, ecs::EcsEntity, const SceneComponents &);
} // namespace veingine::scene
