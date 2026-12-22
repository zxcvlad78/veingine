#pragma once
#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/system.hpp"

namespace veingine::renderer3d {
// Ordered highest to lowest detail; each level applies when projected size
// is >= min_pixels. The final threshold must be zero.
struct MeshLodLevel {
    assets::AssetHandle mesh;
    float min_pixels;
};
struct MeshLodSet {
    const MeshLodLevel *levels;
    uint32_t count;
    Bounds3D bounds; // local union of every level, including every animated pose
};
// Optional ECS component. Index into shared immutable descriptors owned by
// the application; no per-entity resource leases or duplicated thresholds.
struct MeshLod {
    uint32_t set;
};
struct LodStats {
    uint32_t entities, reduced, changed;
    uint64_t base_triangles, selected_triangles;
};
// Register separately, only when an application uses LOD.
// MeshRenderer (and its Transform dependencies) are automatically required.
ecs::EcsStatus lod_register(ecs::EcsWorld *, const RenderComponents &, ecs::EcsComponent *);
// All levels must be resident typed meshes with identical frame/vertex layout
// and joint count, with non-increasing triangle counts. Rigid native bounds must
// be contained in the common bounds.
// For skins the author must also ensure the same joint mapping/inverse bind
// and conservative animation bounds; joint count alone cannot prove this.
bool lod_validate(const assets::AssetServer *, assets::AssetTypeId mesh_type, const MeshLodSet &);
// Largest width/height of the projected local AABB in viewport pixels.
// A perspective VP is required (clip W is positive view depth). Bounds that
// meet or cross the near plane use +infinity (finest detail, no clipping artifacts).
// Returns false for malformed inputs; output remains unchanged.
bool lod_projected_pixels(const Matrix4 &view_projection, const scene::Matrix4 &transform,
                          const Bounds3D &, float viewport_width, float viewport_height,
                          float near_plane, double *out);
// Run once after hierarchy/camera updates and before ALL passes, including
// shadows. Writes existing MeshRenderer.mesh and its common bounds only.
// Descriptors and retained assets must be immutable through both draws;
// no borrowed payload pointer survives the call. Revalidates shared sets,
// including after a resource reload. No heap allocation or structural changes.
// Stats include all LOD-managed entities, not just camera-visible geometry.
// If false, do not draw this frame (some preceding entities may have updated).
bool lod_update(ecs::EcsWorld *, const RenderComponents &, ecs::EcsComponent lod,
                const MeshLodSet *sets, uint32_t set_count, const assets::AssetServer *,
                assets::AssetTypeId mesh_type, ecs::EcsEntity camera, float viewport_height,
                LodStats *stats = nullptr);
} // namespace veingine::renderer3d
