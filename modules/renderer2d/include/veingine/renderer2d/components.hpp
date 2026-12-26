#pragma once
#include "veingine/assets/types.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/renderer2d/instances.hpp"
#include "veingine/scene/transform.hpp"

namespace veingine::renderer2d {
struct Camera2D {
    Point2 viewport_center;
    float zoom = 1;
};
struct Sprite2D {
    Point2 size, anchor; // local normalized anchor relative to Transform origin
    Point2 uv_min{}, uv_max{1, 1};
    float tint[4]{1, 1, 1, 1};
    assets::AssetHandle texture;
    int32_t order;
    BlendMode blend = BlendMode::alpha;
};
inline constexpr ecs::EcsComponentDesc sprite2d_storage{sizeof(Sprite2D),alignof(Sprite2D),ecs::ECS_ARCHETYPE};
struct RenderComponents {
    scene::SceneComponents scene;
    ecs::EcsComponent camera, sprite;
};
// Renderable/camera/light components require the common scene Transform.
ecs::EcsStatus render_register(ecs::EcsWorld *, const scene::SceneComponents &, RenderComponents *);
} // namespace veingine::renderer2d
