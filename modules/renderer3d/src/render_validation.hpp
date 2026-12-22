#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/renderer3d/components.hpp"

namespace veingine::renderer3d::detail {
bool render_components_valid(const ecs::EcsWorld *, const RenderComponents &);
bool mesh_geometry_valid(const MeshRenderer &, const Mesh3D &, const scene::Matrix4 &);
// PBR dependencies may use separately registered sRGB/linear/mask loaders.
// Verify actual resident type tag before interpreting the payload.
const graphics::Texture *texture_asset(const assets::AssetServer *, assets::AssetHandle);
} // namespace veingine::renderer3d::detail
