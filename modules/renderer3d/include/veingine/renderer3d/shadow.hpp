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
// Fit a full square extent around center (world units) to the camera's
// intersection with a horizontal receiver plane over the given logical
// screen region, including a non-negative radial caster/receiver margin.
// A containing sphere gives conservative XY bounds for any light direction.
// Use additional margin for texel stabilization and receiver height variation.
// Returns false, leaving output unchanged, if a corner misses the plane
// (including a horizon crossing), inputs are invalid, or the required extent
// exceeds max_extent. Caller can fall back to its configured maximum.
bool shadow_ground_extent(float *out, const View3D &, float logical_width, float logical_height,
                          float playable_top, float playable_bottom, float ground_y, Vec3 center,
                          float caster_margin, float max_extent);

// Authored increasing slice end depths, camera near plane is the first
// start. Last end may be less than camera far: beyond it no shadow is sampled.
// Caster extension is metres toward the sun; margin is radial metres.
struct CascadeShadowView {
    uint32_t count{};
    float far_depth[max_shadow_cascades]{};
    float caster_extension{}, margin{}, bias{};
    bool stabilize{};
    // Half-width as fraction of the smaller neighboring camera slice.
    // Zero disables transitions; strictly less than 1/2 prevents triple overlap.
    float transition_fraction{};
};
bool shadow_cascade_fit(ShadowCascades *, const View3D &, Vec3 towards_light,
                        const CascadeShadowView &, int tile_resolution);
struct ShadowPass;
// Owns a depth-only render target, shadow program and bounded scratch.
// All GL operations require the creating context on its owner thread; the
// server/resource handles must stay pinned while a draw is in progress.
ShadowPass *shadow_create(uint32_t max_visible, int resolution, const assets::AssetServer *,
                          assets::AssetTypeId mesh_type, assets::AssetTypeId texture_type,
                          graphics::RenderError *, assets::AssetTypeId material_type = {},
                          uint32_t max_skinned = 0,uint32_t material_cache_entries = 0,
                          uint32_t cascade_count = 1);
void shadow_destroy(ShadowPass *);
// Call after hierarchy update. Uses authoritative ECS renderables and the
// light's transformed +Z axis, not a second scene. Mesh frame/instance caches
// may be changed just as in render_draw. Restores altered external GL state.
// Supports opaque and PBR alpha-cutout geometry, including skinned casters
// with the same validated palette and pose as the color pass. max_skinned=0
// excludes skinned casters; provide a sufficient explicit capacity to draw them.
bool shadow_draw(ShadowPass *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity light,
                 const ShadowView &, graphics::RenderError *, double visual_seconds=0,const PbrWind *wind=nullptr);
// Optional atlas pass; create with matching cascade_count >= 2. Staging
// buffers hold the union of visible casters (max_visible counts unique ECS
// casters across the atlas); max_skinned remains the per-tile capacity.
// Stats sum actual tile submissions, but resource resolution counts actual
// shared traversal calls. Failure never publishes a partial atlas.
bool shadow_draw_cascades(ShadowPass *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity light,
                          const View3D &, const CascadeShadowView &, graphics::RenderError *,
                          double visual_seconds=0,const PbrWind *wind=nullptr);
// Borrowed completed resource for render_draw/lit_draw. Null before a
// successful pass or after a failed attempt. Expires on next draw/destroy.
const DirectionalShadow *shadow_result(const ShadowPass *);
RenderStats shadow_stats(const ShadowPass *);
} // namespace veingine::renderer3d
