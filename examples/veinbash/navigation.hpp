#pragma once
#include "map.hpp"

namespace veingine::examples::veinbash {
struct FlowField;
enum class FlowStatus : uint8_t { step, reached, unreachable, stale, invalid };
// One reusable, bounded field per shared goal/clearance group. No per-entity
// scratch or query allocation. World owner rebuilds on explicit terrain change.
FlowField *flow_create(uint32_t max_cells, size_t max_bytes);
void flow_destroy(FlowField *);
size_t flow_allocated_bytes(const FlowField *); // requested object and all reusable arrays
// Reverse shortest paths on four orthogonal neighbors. Edge cost is the
// positive terrain cost of entering the destination. Radius uses conservative
// axis-aligned square clearance at cell centers. Zero means point navigation.
// A failed build invalidates the field rather than exposing the previous goal.
bool flow_build(FlowField *, const TerrainMap *, uint32_t target, float radius = 0);
FlowStatus flow_next(const FlowField *, const TerrainMap *, uint32_t from, uint32_t *next,
                     uint64_t *distance = nullptr);
} // namespace veingine::examples::veinbash
