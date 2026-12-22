#pragma once
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include "veingine/scene/transform.hpp"

namespace veingine::renderer3d {
struct Camera3D {
    float vertical_fov, aspect, near_plane, far_plane;
};
struct MeshRenderer {
    Mesh3D *mesh;
    Material3D material;
    Bounds3D bounds;
    uint32_t frame_a{}, frame_b{};
    float frame_mix{};
    bool has_bounds{};
};
struct DirectionalLight {
    float color[3], ambient[3];
};
struct RenderComponents {
    scene::SceneComponents scene;
    ecs::EcsComponent camera, mesh, light;
};
// Renderable/camera/light components require the common scene Transform.
ecs::EcsStatus render_register(ecs::EcsWorld *, const scene::SceneComponents &, RenderComponents *);
} // namespace veingine::renderer3d
