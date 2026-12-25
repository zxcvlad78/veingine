#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/renderer3d/mesh.hpp"
namespace veingine::renderer3d {
// GPU mesh backend. Worker decoding and portable file formats belong to
// veingine::assets; the owner-thread finalizer only uploads validated MeshData.
struct MeshAssetSettings {
    graphics::BufferUsage usage;
    bool skin_influence_bounds{}; // opt-in cold metadata for posed inspection
};
// Custom compatible loaders returning Mesh3D may opt in to this native type tag.
const void *mesh_asset_type_tag();
// Raw portable mesh bytes (asset path/key may have any suffix).
assets::AssetLoader mesh_asset_loader(MeshAssetSettings *);
// Raw portable skinned bind-pose mesh bytes (asset path/key may have any suffix).
assets::AssetLoader skinned_mesh_asset_loader(MeshAssetSettings *);
// Format-aware .mesh/.obj/.skmesh file/input loader, same native Mesh3D payload.
assets::AssetLoader mesh_file_asset_loader(MeshAssetSettings *);
} // namespace veingine::renderer3d
