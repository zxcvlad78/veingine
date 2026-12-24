#pragma once
#include "simulation/world/map.hpp"
#include "veingine/assets/mesh.hpp"
namespace veingine::examples::veinbash {
// Radial half-widths in actual world metres, computed from the authored UI
// pixel width by the shared camera-facing adapter. One sample per segment.
struct GroundRingWidth {float fill,border;};
enum class GroundRingResult:uint8_t {ok,limit,invalid};
// Clip a convex annulus sector to each native terrain triangle/deck. No
// raised plane/chord approximation. Append is atomic on overflow/error.
// Output budget is nonindexed triangle vertices; work budget counts cell
// candidates, bounding large rings even where clipped geometry is empty.
GroundRingResult ground_ring_append(const TerrainDefinition &,float x,float z,float radius,const GroundRingWidth *,uint32_t samples,
    const float color[3],const float outline[3],assets::MeshVertex *,uint32_t capacity,uint32_t *count,uint32_t *cell_budget);
// Actual support at a point: bridge deck first, otherwise ground. No water
// overlay means portions under opaque water are naturally depth-occluded.
bool ground_ring_height(const TerrainDefinition &,float x,float z,float *height);
}
