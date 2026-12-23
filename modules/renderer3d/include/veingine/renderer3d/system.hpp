#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/renderer3d/components.hpp"
namespace veingine::renderer3d {
struct RenderScratch;
struct RenderStats {
    uint32_t submitted, culled, unavailable, draw_calls;
    size_t allocated_bytes;
    uint64_t triangles{}; // actual submitted triangle primitives, including instances
};
// texture_type is the legacy albedo type. PBR dependencies use their actual
// registered native texture payload tags (sRGB/linear/mask types may differ).
RenderScratch *render_create(uint32_t max_visible, const assets::AssetServer *, assets::AssetTypeId mesh_type,
                             assets::AssetTypeId texture_type, assets::AssetTypeId material_type = {},
                             uint32_t max_skinned = 0);
void render_destroy(RenderScratch *);
RenderStats render_stats(const RenderScratch *);
// Borrow backend and target. Call after scene hierarchy update, on GL owner
// thread; query current world, no second scene ownership or CPU frame alloc.
bool render_draw(RenderScratch *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity camera,
                 ecs::EcsEntity light, const LitProgram &, const DirectionalShadow *,
                 graphics::RenderError *, double visual_seconds = 0);
} // namespace veingine::renderer3d
