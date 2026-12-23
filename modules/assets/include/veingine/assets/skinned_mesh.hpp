#pragma once
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/skeleton_layout.hpp"

namespace veingine::assets {
// Bind-pose geometry. Joint indices reference a separate authored skeleton's
// exact palette ordering. Unused weights are zero, but all indices in range.
struct SkinnedMeshVertex {
    TexturedMeshVertex vertex;
    uint32_t joints[4];
    float weights[4];
};
struct SkinnedMeshData {
    uint32_t count, index_count, joint_count;
    const SkinnedMeshVertex *vertices;
    const uint32_t *indices;
    float bounds_min[3], bounds_max[3]; // bind pose only, NOT animated bounds
    SkeletonLayoutId layout{};
};
// VSKM v1: ASCII magic, LE u32 version, count, index_count, joint_count;
// 76 bytes/vertex (11 LE f32, four LE u32 joints, four LE f32 weights),
// then LE u32 indices. Exact payload size. Sum tolerance 1e-4 (binary32).
// VSKM v2 adds LE u32 layout byte count and canonical layout wire before geometry.
// V1 decode/encode remains available for offline migration; its layout is unknown.
size_t skinned_mesh_asset_size(size_t count,size_t index_count,uint32_t joint_count,size_t layout_bytes=0);
bool skinned_mesh_vertices_valid(const SkinnedMeshVertex *, size_t count, uint32_t joint_count);
bool skinned_mesh_asset_encode(void *output, size_t capacity, const SkinnedMeshVertex *, size_t count,
                               const uint32_t *indices, size_t index_count, uint32_t joint_count, SkeletonLayoutWire layout={});
AssetError skinned_mesh_decode_native(const AssetInput &, AssetArena *, SkinnedMeshData **out);
// Shared file dispatch for a backend that supports both layouts. Exactly one
// pointer is non-null on success; data remains arena-owned.
struct MeshGeometryData {
    const MeshData *rigid;
    const SkinnedMeshData *skinned;
};
AssetError mesh_decode_geometry_file(const AssetInput &, AssetArena *, MeshGeometryData **out);
const void *skinned_mesh_source_type_tag();
AssetLoader skinned_mesh_source_loader();
} // namespace veingine::assets
