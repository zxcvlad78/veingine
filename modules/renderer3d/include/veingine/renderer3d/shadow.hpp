#pragma once
#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/system.hpp"

namespace veingine::renderer3d {
// Width, height and depth are full light-space extents in world units. The
// volume is centered on center; bias is normalized depth units, not metres.
// stabilize snaps its light-space XY center to the shadow texel grid.
struct ShadowView {
    Vec3 center;
    float width, height, depth, bias;
    bool stabilize;
};
// Pure CPU directional projection; towards_light has the same convention as
// DirectionalLightParams::direction. Output is unchanged on invalid input.
bool shadow_view_projection(Matrix4 *, Vec3 towards_light, const ShadowView &, int resolution);

struct ShadowPass;
// Owns a depth-only render target, shadow program and bounded scratch.
// All GL operations require the creating context on its owner thread; the
// server/resource handles must stay pinned while a draw is in progress.
ShadowPass *shadow_create(uint32_t max_visible, int resolution, const assets::AssetServer *,
                          assets::AssetTypeId mesh_type, assets::AssetTypeId texture_type,
                          graphics::RenderError *, assets::AssetTypeId material_type = {},
                          uint32_t max_skinned = 0);
void shadow_destroy(ShadowPass *);
// Call after hierarchy update. Uses authoritative ECS renderables and the
// light's transformed +Z axis, not a second scene. Mesh frame/instance caches
// may be changed just as in render_draw. Restores altered external GL state.
// Supports opaque and PBR alpha-cutout geometry, including skinned casters
// with the same validated palette and pose as the color pass. max_skinned=0
// excludes skinned casters; provide a sufficient explicit capacity to draw them.
bool shadow_draw(ShadowPass *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity light,
                 const ShadowView &, graphics::RenderError *);
// Borrowed completed resource for render_draw/lit_draw. Null before a
// successful pass or after a failed attempt. Expires on next draw/destroy.
const DirectionalShadow *shadow_result(const ShadowPass *);
RenderStats shadow_stats(const ShadowPass *);
} // namespace veingine::renderer3d
