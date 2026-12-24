#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::spatial {
struct Point {
    uint64_t key;
    float x, z;
};
struct GridConfig {
    float min_x, min_z, cell_size;
    uint32_t columns, rows, max_points;
};
struct GridStats {
    uint32_t points, cells;
    size_t allocated_bytes; // Persistent requested storage, not allocator overhead.
};
enum SpatialStatus { SPATIAL_OK, SPATIAL_INVALID, SPATIAL_LIMIT };
struct QueryResult {
    SpatialStatus status;
    uint32_t matched, written;
};
using PointVisitor = bool (*)(const Point *, void *context);
struct VisitResult {
    SpatialStatus status;
    uint32_t visited;
    bool stopped;
};
struct Grid;

// Owns bounded snapshot storage. Bounds are half-open on both axes:
// [min, min + cell_size * dimension). All allocation happens at creation.
// Creation, rebuild and destruction are owner-thread-only; no queries may
// overlap rebuild/destruction. Concurrent read-only queries may use the same
// immutable grid, with distinct caller-owned output buffers.
Grid *grid_create(GridConfig);
void grid_destroy(Grid *);
GridStats grid_stats(const Grid *);
// Tests the same finite, half-open position bounds as grid_rebuild.
bool grid_contains(const Grid *, float x, float z);

// Copies only key and position, not entity state. Keys are opaque and may
// repeat; each input element is a distinct point. Invalid or over-capacity
// input leaves the last successful snapshot unchanged. Count zero clears it.
SpatialStatus grid_rebuild(Grid *, const Point *, uint32_t count);

// Exact closed-circle test in double precision for finite coordinates and
// nonnegative finite radius. The query center may be outside grid bounds.
// Stable output order: increasing row, then column, then input order within a
// cell. Counts all matches even when the output fills (SPATIAL_LIMIT). Passing
// capacity=0 performs a count-only query (SPATIAL_OK), and may omit out.
// Cost depends on intersected rows and local candidate density, not all points
// outside the query's bounding cells. A dense crowd can still have many hits.
QueryResult grid_query_radius(const Grid *, float x, float z, float radius, Point *out, uint32_t capacity);
// Visitor receives each exact match without copying a result buffer. False
// stops immediately; visited includes the callback that requested the stop.
// The pointed-to snapshot data is read-only and borrowed until rebuild.
// Visitors must not rebuild/destroy the grid and may issue nested read queries.
VisitResult grid_visit_radius(const Grid *, float x, float z, float radius, PointVisitor, void *context);
} // namespace veingine::spatial
