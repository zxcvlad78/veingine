#pragma once
#include "veingine/assets/types.hpp"
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include "veingine/scene/transform.hpp"

namespace veingine::renderer3d {
struct Camera3D {
    float vertical_fov, aspect, near_plane, far_plane;
};
struct MeshRenderer {
    assets::AssetHandle mesh, albedo; // zero albedo means untextured
    float tint[4]{1, 1, 1, 1};
    Bounds3D bounds; // Explicit override when has_bounds; otherwise native resource bounds.
    uint32_t frame_a{}, frame_b{};
    float frame_mix{};
    bool has_bounds{};
    // Optional shared PBR material. When assigned, legacy albedo must be zero.
    assets::AssetHandle material{};
    float team_color[3]{1, 1, 1}; // Linear per-instance mask tint.
};
struct DirectionalLight {
    float color[3], ambient[3];
    EnvironmentLight environment{};
};
struct RenderComponents {
    scene::SceneComponents scene;
    ecs::EcsComponent camera, mesh, light;
};
// Renderable/camera/light components require the common scene Transform.
ecs::EcsStatus render_register(ecs::EcsWorld *, const scene::SceneComponents &, RenderComponents *);
} // namespace veingine::renderer3d
