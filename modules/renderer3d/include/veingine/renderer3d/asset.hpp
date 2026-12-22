#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/renderer3d/mesh.hpp"
namespace veingine::renderer3d {
// Portable native mesh payload: LE u32 vertex count per frame, frames,
// index count, layout (0=Vertex3D, 1=TexturedVertex3D), then LE f32 vertex
// attributes, then LE u32 indices. Owner finalize uploads the GPU resource.
struct MeshAssetSettings {
    graphics::BufferUsage usage;
};
// Custom compatible loaders returning Mesh3D may opt in to this native type tag.
const void *mesh_asset_type_tag();
assets::AssetLoader mesh_asset_loader(MeshAssetSettings *);
size_t mesh_asset_size(size_t vertex_count_per_frame, unsigned frames, size_t index_count, bool textured);
bool mesh_asset_encode(void *output, size_t capacity, const void *vertices, size_t vertex_count_per_frame,
                       unsigned frames, const uint32_t *indices, size_t index_count, bool textured);
} // namespace veingine::renderer3d
