#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {
// Stable schema affinity key, independent of file extension and renderer.
inline constexpr char mesh_asset_kind[]="mesh";
// Backend-independent CPU mesh data. Every frame has the same vertex count
// and topology; indices (if present) reference a vertex within one frame.
struct MeshVertex {
    float position[3], color[3], normal[3];
};
struct TexturedMeshVertex {
    MeshVertex vertex;
    float uv[2];
};
struct MeshData {
    uint32_t count, frames, index_count;
    bool textured;
    const void *vertices; // MeshVertex[] or TexturedMeshVertex[], all frames
    const uint32_t *indices;
    float bounds_min[3], bounds_max[3]; // local AABB includes every frame
};
// Borrow a vertex from already validated MeshData. Caller bounds index by
// count*frames; the native textured/untextured layouts share this base vertex.
inline const MeshVertex &mesh_vertex(const MeshData &mesh,size_t index){
    return mesh.textured?static_cast<const TexturedMeshVertex *>(mesh.vertices)[index].vertex:
        static_cast<const MeshVertex *>(mesh.vertices)[index];
}
// Native format: LE u32 count, frames, index_count, layout (0/1), finite LE
// f32 attributes and LE u32 indices. Encoded size zero means invalid counts.
size_t mesh_asset_size(size_t count, unsigned frames, size_t index_count, bool textured);
// Rejects overlapping input/output buffers; failure leaves output unchanged.
bool mesh_asset_encode(void *output, size_t capacity, const void *vertices, size_t count, unsigned frames,
                       const uint32_t *indices, size_t index_count, bool textured);
// Decode into arena-owned normalized CPU data. Output only changes on success.
// Native loader ignores path suffix; file loader selects .mesh/.obj explicitly.
AssetError mesh_decode_native(const AssetInput &, AssetArena *, MeshData **out);
AssetError mesh_decode_file(const AssetInput &, AssetArena *, MeshData **out);
// Ready resource is MeshData, no owner-thread GPU finalize or external handles.
const void *mesh_source_type_tag();
AssetLoader mesh_source_loader(bool file_formats);
} // namespace veingine::assets
