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
    uint64_t mesh_lookups{}, albedo_lookups{}, material_lookups{}, palette_lookups{};
    uint64_t material_resolutions{}, material_dependency_lookups{}; // texture/array resolver calls
    uint32_t point_tiles{},point_tile_indices{};
    uint32_t point_lights{},point_lights_culled{}; // actual local lights submitted/rejected by visibility
};
// texture_type is the legacy albedo type. PBR dependencies use their actual
// registered native texture payload tags (sRGB/linear/mask types may differ).
// material_cache_entries is an optional working-set hint, clamped to max_visible.
// Zero/one uses one inline slot. Others allocate once; excess distinct handles
// use the inline fallback and never limit valid material composition.
// max_point_lights reserves a packed float buffer only when nonzero.
// Scene point lights are extracted once if the program supports them; if
// visible lights exceed either program or scratch capacity, fail before draws.
// Optional tile storage allocates once; same nonzero tile_pixels as program,
// source/tile/index limits are the smaller of the two supplied budgets.
RenderScratch *render_create(uint32_t max_visible, const assets::AssetServer *, assets::AssetTypeId mesh_type,
                             assets::AssetTypeId texture_type, assets::AssetTypeId material_type = {},
                             uint32_t max_skinned = 0,uint32_t material_cache_entries = 0,uint32_t max_point_lights = 0,
                             PointTileBudget point_tiles={});
void render_destroy(RenderScratch *);
RenderStats render_stats(const RenderScratch *);
// Shared immutable material and ECS lighting resolution for extra bounded
// passes using the same lit program and resident typed texture assets.
bool render_material_resolve(const assets::AssetServer *,const PbrMaterialAsset &,Material3D *);
// Resolve the one authoritative ECS transform and authored projection.
// Projection validity is checked by camera3d_matrix/projection/ray.
// Missing or mismatched components and nonaffine transforms preserve output.
bool render_camera_resolve(const ecs::EcsWorld *,const RenderComponents &,ecs::EcsEntity,View3D *);
bool render_light_resolve(const ecs::EcsWorld *,const RenderComponents &,ecs::EcsEntity,DirectionalLightParams *);
// Borrow backend and target. Call after scene hierarchy update, on GL owner
// thread; query current world, no second scene ownership or CPU frame alloc.
// Opaque/cutout batching groups identical draw keys; equivalent instances
// have no promised order. Shared PBR alpha_blend items follow in descending
// camera depth of the transformed local bounds center (origin if no bounds),
// ties in extraction order. Only adjacent equivalent keys share an ordered
// instanced draw; intersection/triangle sorting is not supported. The pass
// reuses its existing bounded staging allocation.
bool render_draw(RenderScratch *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity camera,
                 ecs::EcsEntity light, const LitProgram &, const DirectionalShadow *,
                 graphics::RenderError *, double visual_seconds = 0,const PbrWind *wind=nullptr);
// Render only an explicit bounded entity list, using its current ECS state
// and shared material/palette/mesh asset leases. Optional mesh_override is
// another LOD of the SAME authored mesh/layout; caller guarantees rig/layout
// compatibility. No whole-world query, scene mutation, or extra simulation.
// Local point lights are not extracted for this explicit preview pass.
// A separate scratch keeps world pass statistics independent. Call on the GL
// owner after hierarchy update and with caller-owned target/state installed.
struct RenderItem { ecs::EcsEntity entity{}; assets::AssetHandle mesh_override{}; };
bool render_draw_entities(RenderScratch *, ecs::EcsWorld *, const RenderComponents &,
                          const RenderItem *, uint32_t count, const View3D &,
                          const DirectionalLightParams &, const LitProgram &,
                          graphics::RenderError *, double visual_seconds=0);
} // namespace veingine::renderer3d
