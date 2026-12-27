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
    // Optional relative deadband [0,1). Zero preserves stateless selection.
    // A lower-detail transition uses pixels/(1-hysteresis), a higher-detail
    // transition pixels/(1+hysteresis), bounded to the requested direction.
    // Existing MeshRenderer.mesh is the retained level; no extra per-row state.
    float hysteresis{};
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
// Skins must have the same verified layout identity at every level; author
// the conservative bounds for all playable poses separately.
bool lod_validate(const assets::AssetServer *, assets::AssetTypeId mesh_type, const MeshLodSet &);
// Largest width/height of the projected local AABB in viewport pixels.
// Perspective VP uses positive view depth (clip W); orthographic VP has
// constant positive W. Bounds meeting/crossing the near plane use +infinity
// (finest detail): W<=near for perspective, clip Z<=-W for orthographic.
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
// Optional prepared descriptor view. Caller owns the immutable input sets,
// levels and both scratch buffers, which must not overlap. Supply count offset
// entries and triangle_capacity count entries (one per level across all sets).
// Keep those buffers immutable while using the resulting view; never reuse an
// earlier copy after changing either buffer. Only use views produced by lod_prepare.
// Preparation invalidates the old output even on failure. No handle retention:
// final release of a ready asset or successful
// publication anywhere on the same server conservatively invalidates this view.
struct PreparedLodSets {
    const MeshLodSet *sets;
    const size_t *offsets;
    const uint64_t *triangles;
    uint32_t count;
    assets::AssetTypeId type;
    uint64_t revision;
};
bool lod_prepare(const assets::AssetServer *, assets::AssetTypeId type,
                 const MeshLodSet *, uint32_t count, size_t *offsets,
                 uint64_t *triangles, size_t triangle_capacity, PreparedLodSets *);
// On stale preparation fail before ECS writes. Caller may reprepare, or use
// lod_update() for uncached validation. Asset server must not mutate mid-call.
bool lod_update_prepared(ecs::EcsWorld *, const RenderComponents &, ecs::EcsComponent lod,
                         const PreparedLodSets &, const assets::AssetServer *, ecs::EcsEntity camera,
                         float viewport_height, LodStats *stats = nullptr);
} // namespace veingine::renderer3d
