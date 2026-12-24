#include "veingine/spatial/grid.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::spatial {
struct Grid {
    GridConfig config;
    double max_x, max_z;
    uint32_t cells, count;
    size_t bytes;
    Point *points;     // Dense cell-ordered snapshot.
    uint32_t *offsets; // Cell spans with final point-count sentinel.
    uint32_t *scratch; // Reused first for counts, then write cursors.
};
static bool account(size_t &n, size_t count, size_t size) {
    if (count > (SIZE_MAX - n) / size)
        return false;
    n += count * size;
    return true;
}
Grid *grid_create(GridConfig config) {
    if (!isfinite(config.min_x) || !isfinite(config.min_z) || !isfinite(config.cell_size) ||
        config.cell_size <= 0 || !config.columns || !config.rows || !config.max_points)
        return nullptr;
    const uint64_t cell_count = uint64_t(config.columns) * config.rows;
    if (cell_count >= UINT32_MAX)
        return nullptr;
    const uint32_t cells = static_cast<uint32_t>(cell_count);
    const double max_x = double(config.min_x) + double(config.cell_size) * config.columns;
    const double max_z = double(config.min_z) + double(config.cell_size) * config.rows;
    // Reject degenerate extents caused by loss of significance at extreme
    // coordinates rather than silently accepting an empty spatial domain.
    if (!isfinite(max_x) || !isfinite(max_z) || max_x <= config.min_x || max_z <= config.min_z)
        return nullptr;
    size_t bytes = sizeof(Grid);
    if (!account(bytes, config.max_points, sizeof(Point)) ||
        !account(bytes, size_t(cells) + 1, sizeof(uint32_t)) || !account(bytes, cells, sizeof(uint32_t)))
        return nullptr;
    auto *g = static_cast<Grid *>(calloc(1, sizeof(Grid)));
    if (!g)
        return nullptr;
    g->config = config;
    g->max_x = max_x;
    g->max_z = max_z;
    g->cells = cells;
    g->bytes = bytes;
    g->points = static_cast<Point *>(malloc(size_t(config.max_points) * sizeof(Point)));
    g->offsets = static_cast<uint32_t *>(calloc(size_t(cells) + 1, sizeof(uint32_t)));
    g->scratch = static_cast<uint32_t *>(malloc(size_t(cells) * sizeof(uint32_t)));
    if (!g->points || !g->offsets || !g->scratch) {
        grid_destroy(g);
        return nullptr;
    }
    return g;
}
void grid_destroy(Grid *g) {
    if (!g)
        return;
    free(g->points);
    free(g->offsets);
    free(g->scratch);
    free(g);
}
GridStats grid_stats(const Grid *g) { return g ? GridStats{g->count, g->cells, g->bytes} : GridStats{}; }
static uint32_t axis_cell(double coordinate, double origin, double size, uint32_t dimension) {
    if (coordinate <= origin)
        return 0;
    const double index = (coordinate - origin) / size;
    // Also covers upper-bound rounding and clipped query extents.
    return index >= dimension ? dimension - 1 : static_cast<uint32_t>(index);
}
static uint32_t cell(const Grid *g, float x, float z) {
    const auto &c = g->config;
    return axis_cell(z, c.min_z, c.cell_size, c.rows) * c.columns +
           axis_cell(x, c.min_x, c.cell_size, c.columns);
}
static bool contains(const Grid *g, float x, float z) {
    const auto &c = g->config;
    return isfinite(x) && isfinite(z) && x >= c.min_x && z >= c.min_z &&
           x < g->max_x && z < g->max_z;
}
bool grid_contains(const Grid *g, float x, float z) { return g && contains(g, x, z); }
SpatialStatus grid_rebuild(Grid *g, const Point *points, uint32_t count) {
    if (!g || (count && !points))
        return SPATIAL_INVALID;
    if (count > g->config.max_points)
        return SPATIAL_LIMIT;
    memset(g->scratch, 0, size_t(g->cells) * sizeof(uint32_t));
    // Validate before touching published offsets or points. Scratch alone may
    // change on rejection and is cleared by the next rebuild.
    for (uint32_t i = 0; i < count; ++i) {
        const auto &p = points[i];
        if (!contains(g, p.x, p.z))
            return SPATIAL_INVALID;
        ++g->scratch[cell(g, p.x, p.z)];
    }
    uint32_t sum = 0;
    for (uint32_t i = 0; i < g->cells; ++i) {
        const uint32_t length = g->scratch[i];
        g->offsets[i] = g->scratch[i] = sum;
        sum += length; // Total is exactly count, which fits uint32_t.
    }
    g->offsets[g->cells] = sum;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &p = points[i];
        g->points[g->scratch[cell(g, p.x, p.z)]++] = p;
    }
    g->count = count;
    return SPATIAL_OK;
}
static QueryResult scan_radius(const Grid *g, float x, float z, float radius, Point *out, uint32_t capacity,
                               PointVisitor visitor, void *context, bool *stopped) {
    if (!g || !isfinite(x) || !isfinite(z) || !isfinite(radius) || radius < 0 || (capacity && !out))
        return {SPATIAL_INVALID, 0, 0};
    QueryResult result{SPATIAL_OK, 0, 0};
    const auto &c = g->config;
    const double lo_x = double(x) - radius, hi_x = double(x) + radius;
    const double lo_z = double(z) - radius, hi_z = double(z) + radius;
    if (!g->count || hi_x < c.min_x || hi_z < c.min_z || lo_x >= g->max_x || lo_z >= g->max_z)
        return result;
    const uint32_t first_col = axis_cell(lo_x, c.min_x, c.cell_size, c.columns);
    const uint32_t last_col = axis_cell(hi_x, c.min_x, c.cell_size, c.columns);
    const uint32_t first_row = axis_cell(lo_z, c.min_z, c.cell_size, c.rows);
    const uint32_t last_row = axis_cell(hi_z, c.min_z, c.cell_size, c.rows);
    const double radius_squared = double(radius) * radius;
    for (uint32_t row = first_row; row <= last_row; ++row) {
        const uint32_t base = row * c.columns;
        // Adjacent cells share a contiguous dense point span; skip empty cells
        // without branches and scan the intersected columns as one range.
        const uint32_t begin = g->offsets[base + first_col];
        const uint32_t end = g->offsets[base + last_col + 1];
        for (uint32_t i = begin; i < end; ++i) {
            const auto &p = g->points[i];
            const double dx = double(p.x) - x, dz = double(p.z) - z;
            if (dx * dx + dz * dz > radius_squared)
                continue;
            ++result.matched;
            if (visitor && !visitor(&p, context)) {
                *stopped = true;
                return result;
            }
            if (result.written < capacity)
                out[result.written++] = p;
        }
    }
    if (capacity && result.matched > capacity)
        result.status = SPATIAL_LIMIT;
    return result;
}
QueryResult grid_query_radius(const Grid *g, float x, float z, float radius, Point *out, uint32_t capacity) {
    return scan_radius(g, x, z, radius, out, capacity, nullptr, nullptr, nullptr);
}
VisitResult grid_visit_radius(const Grid *g, float x, float z, float radius, PointVisitor visitor,
                              void *context) {
    if (!visitor)
        return {SPATIAL_INVALID, 0, false};
    bool stopped = false;
    const auto result = scan_radius(g, x, z, radius, nullptr, 0, visitor, context, &stopped);
    return {result.status, result.matched, stopped};
}
} // namespace veingine::spatial
