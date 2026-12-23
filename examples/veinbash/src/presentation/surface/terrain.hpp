#pragma once
#include "simulation/world/map.hpp"
namespace veingine::examples::veinbash {
// Exact ray intersection with the two triangles per authored terrain cell.
// Parameter is in ray units; direction need not be normalized.
bool terrain_raycast(const TerrainDefinition &,const float origin[3],const float direction[3],double *parameter);
}
