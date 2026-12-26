#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"

namespace veingine::examples {
struct MeshFixture {
    assets::AssetServer *server{};
    assets::AssetTypeId type{};
    assets::AssetHandle *handles{};
};
inline constexpr char diamond_key[]="demo/diamond.mesh";
inline constexpr char grid_key[]="demo/grid.mesh";
void mesh_fixture_destroy(MeshFixture *);
bool diamond_meshes(MeshFixture *,uint32_t count);
// Explicit authored subdivision; equal-sized coplanar triangles.
bool grid_mesh(MeshFixture *,uint32_t divisions,float extent);
} // namespace veingine::examples
