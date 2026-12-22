#pragma once
#include "veingine/scene/transform.hpp"
namespace veingine::scene {
struct Visibility {
    bool visible = true;
};
// Absent Visibility means visible for a live entity. Stale handles are not visible.
bool scene_visible(const ecs::EcsWorld *, ecs::EcsEntity, const SceneComponents &);
} // namespace veingine::scene
