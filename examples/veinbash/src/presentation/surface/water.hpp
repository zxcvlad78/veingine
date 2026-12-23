#pragma once
#include "simulation/world/map.hpp"
namespace veingine::examples::veinbash {
struct WaterSurfaceStyle {
    float depth_range;
    float shallow[3], deep[3]; // linear vertex tint multipliers
};
// Build native textured mesh from the intersection of the actual terrain
// triangles with the authored water plane. No GL, no submerged dry land.
// Caller frees returned bytes; empty/dry map succeeds with nullptr/zero.
bool water_surface_mesh(const TerrainDefinition &,const WaterSurfaceStyle &,size_t budget,
                        uint8_t **bytes,size_t *size);
// First visible terrain, water or bridge-deck hit used by world clicks.
bool world_surface_raycast(const TerrainDefinition &,const float origin[3],
                           const float direction[3],double *parameter);
}
