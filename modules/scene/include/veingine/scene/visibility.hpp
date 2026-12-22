#pragma once
#include "veingine/scene/transform.hpp"
namespace veingine::scene {
struct Visibility {
    bool visible = true;
};
// Absent Visibility means visible. One component shared by 2D and 3D renderers.
bool scene_visible(const ecs::EcsWorld *, ecs::EcsEntity, const SceneComponents &);
} // namespace veingine::scene
