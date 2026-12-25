#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/renderer3d/components.hpp"

namespace veingine::renderer3d::detail {
inline uint64_t mesh_triangle_count(const Mesh3D &m) {
    const int count = m.index_count > 0 ? m.index_count : m.vertex_count;
    return count > 0 ? uint64_t(count) / 3 : 0;
}
bool render_components_valid(const ecs::EcsWorld *, const RenderComponents &);
bool mesh_geometry_valid(const MeshRenderer &, const Mesh3D &, const scene::Matrix4 &);
// PBR dependencies may use separately registered sRGB/linear/mask loaders.
// Verify actual resident type tag before interpreting the payload.
const graphics::Texture *texture_asset(const assets::AssetServer *, assets::AssetHandle);
const graphics::TextureArray *texture_array_asset(const assets::AssetServer *, assets::AssetHandle);
// Shared color/depth material validation. False+unavailable means a missing
// resource (skip both passes); false+!unavailable means invalid material.
bool resolve_pbr_material(const assets::AssetServer *, const PbrMaterialAsset &, Material3D *,
                          bool *unavailable, uint64_t *dependency_lookups = nullptr);
} // namespace veingine::renderer3d::detail
