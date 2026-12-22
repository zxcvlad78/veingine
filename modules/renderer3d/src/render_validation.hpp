#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/renderer3d/components.hpp"

namespace veingine::renderer3d::detail {
inline uint64_t mesh_triangle_count(const Mesh3D &m) {
    const int count = m.index_count > 0 ? m.index_count : m.vertex_count;
    return count > 0 ? uint64_t(count) / 3 : 0;
}
bool render_components_valid(const ecs::EcsWorld *, const RenderComponents &);
bool resolve_skin(const assets::AssetServer *, const Mesh3D &, const SkinRenderer &, const SkinPalette **,
                  uint32_t *texel_a, uint32_t *texel_b, bool *unavailable);
bool mesh_geometry_valid(const MeshRenderer &, const Mesh3D &, const scene::Matrix4 &);
// PBR dependencies may use separately registered sRGB/linear/mask loaders.
// Verify actual resident type tag before interpreting the payload.
const graphics::Texture *texture_asset(const assets::AssetServer *, assets::AssetHandle);
const graphics::TextureArray *texture_array_asset(const assets::AssetServer *, assets::AssetHandle);
// Shared color/depth material validation. False+unavailable means a missing
// resource (skip both passes); false+!unavailable means invalid material.
bool resolve_pbr_material(const assets::AssetServer *, const PbrMaterialAsset &, Material3D *,
                          bool *unavailable);
} // namespace veingine::renderer3d::detail
