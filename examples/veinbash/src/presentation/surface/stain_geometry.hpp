#pragma once
#include "veingine/assets/mesh.hpp"
#include "content/stain_content.hpp"
#include "simulation/world/map.hpp"
namespace veingine::examples::veinbash {
// Actual canonical subcell footprint, scaled by sqrt(volume/capacity).
// Two exact nonindexed triangles with the native terrain diagonal/normals.
// Bridge/deck and water surface heights are the existing authored geometry.
bool stain_geometry(const TerrainDefinition &,const StainContent &,const surface::StainRecord &,uint32_t capacity_ul,assets::TexturedMeshVertex (&out)[6]);
}
