#pragma once
#include "simulation/world/map.hpp"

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
// Exact clearance graph equivalence for one immutable map geometry. Binary
// power-of-two grids share cell dilation classes; fractional grids retain the
// exact native radius, because rounded cell centres can shift boundaries.
// This key is not a physical radius and must never be used for swept collision.
bool flow_clearance_key(const TerrainMap *,float radius,uint64_t *out);
FlowStatus flow_next(const FlowField *, const TerrainMap *, uint32_t from, uint32_t *next,
                     uint64_t *distance = nullptr);
// Effective weighted cost of a reachable crossed cell, provided the actual
// swept footprint bounds are clear. Reuses proven graph dilation only when
// the entire bounds fit; all other cases use the map's exact footprint raster.
bool flow_swept_cell_cost(const FlowField *,const TerrainMap *,uint32_t crossed,
                          double left,double bottom,double right,double top,uint16_t *cost);
// Exact weighted segment integration over the immutable current field.
// Split at cell edges, validate every crossed swept footprint at the actual
// radius; leave output untouched on invalid/stale/blocked segments.
// As with other flow queries, the caller keeps the map and field immutable
// until the entire query returns.
bool flow_line_cost(const FlowField *,const TerrainMap *,float radius,float ax,float az,float bx,float bz,double *cost);
// Build subtree intervals over the existing shortest-path parent tree. Reuses
// the finished field's heap/position scratch, no per-slot map or allocation.
// A field rebuild invalidates this index; prepare again for formation orders.
bool flow_prepare_tree(FlowField *,const TerrainMap *);
// Route between any two reachable cells of the same tree. This follows the
// parent edges to their common ancestor and reverses the appropriate child
// edge, not a separate shortest-path field per destination. `progress` is a
// monotone rank (not a metric) strictly decreasing at every returned step.
FlowStatus flow_step_to(const FlowField *,const TerrainMap *,uint32_t from,uint32_t destination,
                        uint32_t *next,uint64_t *progress=nullptr);
// Reachability and optional monotone progress rank of the same route as
// flow_step_to, when the caller does not consume the next cardinal edge.
// Shares all field/map revision and tree/destination validity checks.
FlowStatus flow_check_to(const FlowField *,const TerrainMap *,uint32_t from,uint32_t destination,
                         uint64_t *progress=nullptr);
// Actual weighted cost along the stored shared-tree path (not progress rank).
// Includes reverse edges using their true entering-cell cost.
bool flow_path_cost(const FlowField *,const TerrainMap *,uint32_t from,uint32_t destination,uint64_t *cost);
// Nonzero only when every effective terrain cell has the same positive cost.
// Safe fast path for unobstructed uniform terrain: the interior is convex.
uint16_t flow_uniform_cost(const FlowField *,const TerrainMap *);
// Exact sufficient condition for a partially blocked, unweighted graph
// using zero cell-dilation clearance. True only when the entire physical
// AABB is in-map and outside a conservative rectangle of unreachable cells.
// A false result means use normal swept LOS, not that the path is blocked.
bool flow_uniform_bounds(const FlowField *,const TerrainMap *,double left,double bottom,double right,double top);
// Additional sufficient condition on the same unweighted zero-dilation
// graph: the line is separated from an expanded conservative blocked
// rectangle. Padding covers the exact DDA per-cell swept AABBs and rounded
// endpoints. False preserves the original exact DDA fallback.
bool flow_uniform_segment(const FlowField *,const TerrainMap *,float ax,float az,float bx,float bz,float radius);
} // namespace veingine::examples::veinbash
