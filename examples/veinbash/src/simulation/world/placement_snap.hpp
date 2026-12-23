#pragma once
#include "simulation/world/world.hpp"
namespace veingine::examples::veinbash {
struct PlacementChoice {float x,z;PlacementStatus status;};
using PlacementCheck=PlacementStatus (*)(void *,float,float);
// Nearest legal terrain-cell center inside radius; returns requested-point
// rejection if none exists. No mutations/allocations, deterministic ties.
PlacementChoice placement_snap(const TerrainMap *,float x,float z,float radius,PlacementCheck,void *);
}
