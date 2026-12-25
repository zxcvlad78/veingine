#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/renderer3d/components.hpp"
#include "veingine/renderer3d/camera.hpp"
namespace veingine::renderer3d {
struct RenderScratch;
struct RenderStats {
    uint32_t submitted, culled, unavailable, draw_calls;
    size_t allocated_bytes;
    uint64_t triangles{}; // actual submitted triangle primitives, including instances
    uint32_t appearance_instances{}; // actual varying color instance stream uploads
    uint64_t appearance_bytes{}; // bytes uploaded this pass, not resident GPU capacity
};
// texture_type is the legacy albedo type. PBR dependencies use their actual
// registered native texture payload tags (sRGB/linear/mask types may differ).
RenderScratch *render_create(uint32_t max_visible, const assets::AssetServer *, assets::AssetTypeId mesh_type,
                             assets::AssetTypeId texture_type, assets::AssetTypeId material_type = {},
                             uint32_t max_skinned = 0);
void render_destroy(RenderScratch *);
RenderStats render_stats(const RenderScratch *);
// Shared immutable material and ECS lighting resolution for extra bounded
// passes using the same lit program and resident typed texture assets.
bool render_material_resolve(const assets::AssetServer *,const PbrMaterialAsset &,Material3D *);
bool render_light_resolve(const ecs::EcsWorld *,const RenderComponents &,ecs::EcsEntity,DirectionalLightParams *);
// Borrow backend and target. Call after scene hierarchy update, on GL owner
// thread; query current world, no second scene ownership or CPU frame alloc.
bool render_draw(RenderScratch *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity camera,
                 ecs::EcsEntity light, const LitProgram &, const DirectionalShadow *,
                 graphics::RenderError *, double visual_seconds = 0,const PbrWind *wind=nullptr);
// Render only an explicit bounded entity list, using its current ECS state
// and shared material/palette/mesh asset leases. Optional mesh_override is
// another LOD of the SAME authored mesh/layout; caller guarantees rig/layout
// compatibility. No whole-world query, scene mutation, or extra simulation.
// A separate scratch keeps world pass statistics independent. Call on the GL
// owner after hierarchy update and with caller-owned target/state installed.
struct RenderItem { ecs::EcsEntity entity{}; assets::AssetHandle mesh_override{}; };
bool render_draw_entities(RenderScratch *, ecs::EcsWorld *, const RenderComponents &,
                          const RenderItem *, uint32_t count, const View3D &,
                          const DirectionalLightParams &, const LitProgram &,
                          graphics::RenderError *, double visual_seconds=0);
} // namespace veingine::renderer3d
