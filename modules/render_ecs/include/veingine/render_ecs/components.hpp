#pragma once
#include "veingine/renderer2d/instances.hpp"
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include "veingine/scene/transform.hpp"
namespace veingine::render_ecs {
struct Camera2D {
    renderer2d::Point2 viewport_center;
    float zoom = 1;
};
struct Sprite2D {
    renderer2d::Point2 size, anchor; // local normalized anchor relative to Transform origin
    renderer2d::Point2 uv_min{}, uv_max{1, 1};
    float tint[4]{1, 1, 1, 1};
    uint32_t texture;
    int32_t order;
    renderer2d::BlendMode blend = renderer2d::BlendMode::alpha;
};
struct Camera3D {
    float vertical_fov, aspect, near_plane, far_plane;
};
struct MeshRenderer {
    renderer3d::Mesh3D *mesh;
    renderer3d::Material3D material;
    renderer3d::Bounds3D bounds;
    uint32_t frame_a{}, frame_b{};
    float frame_mix{};
    bool has_bounds{};
};
struct DirectionalLight {
    float color[3], ambient[3];
};
struct Visibility {
    bool visible = true;
};
struct RenderComponents {
    scene::SceneComponents scene;
    ecs::EcsComponent camera2d, sprite, camera3d, mesh, light, visibility;
};
// Renderable/camera/light components require the same scene Transform.
ecs::EcsStatus render_register(ecs::EcsWorld *, const scene::SceneComponents &, RenderComponents *);
} // namespace veingine::render_ecs
