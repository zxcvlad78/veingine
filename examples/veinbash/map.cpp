#include "map_detail.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
uint64_t next_identity;
uint64_t identity() {
    uint64_t current = __atomic_load_n(&next_identity, __ATOMIC_RELAXED);
    while (current != UINT64_MAX)
        if (__atomic_compare_exchange_n(&next_identity, &current, current + 1, false, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED))
            return current + 1;
    return 0;
}
struct CellRect {
    uint32_t x0, z0, x1, z1; // exclusive upper bounds
};
bool rectangle(uint32_t columns, uint32_t rows, float size, float x, float z, float width, float depth,
               CellRect *out) {
    if (!isfinite(x) || !isfinite(z) || !isfinite(width) || !isfinite(depth) || width <= 0 || depth <= 0)
        return false;
    const double half_w = double(columns) * size / 2, half_d = double(rows) * size / 2;
    const double left = double(x) - double(width) / 2, right = double(x) + double(width) / 2;
    const double bottom = double(z) - double(depth) / 2, top = double(z) + double(depth) / 2;
    if (left < -half_w || right > half_w || bottom < -half_d || top > half_d ||
        !(left < right && bottom < top))
        return false;
    // Compute in cell coordinates; bounds guard casts and clamp only the
    // rounding noise of an already checked inclusive outer edge.
    const double x0 = fmax(0, floor((left + half_w) / size));
    const double z0 = fmax(0, floor((bottom + half_d) / size));
    const double x1 = fmin(columns, ceil((right + half_w) / size));
    const double z1 = fmin(rows, ceil((top + half_d) / size));
    if (!(x0 < x1 && z0 < z1))
        return false;
    *out = {uint32_t(x0), uint32_t(z0), uint32_t(x1), uint32_t(z1)};
    return true;
}
bool clear(const uint16_t *costs, const uint16_t *overlay, uint32_t columns, CellRect rect) {
    for (uint32_t z = rect.z0; z < rect.z1; ++z)
        for (uint32_t x = rect.x0; x < rect.x1; ++x) {
            const uint32_t cell = x + z * columns;
            if (!costs[cell] || (overlay && overlay[cell]))
                return false;
        }
    return true;
}
} // namespace

bool terrain_dimensions(uint32_t columns, uint32_t rows, float cell_size, uint32_t *count, float *width,
                        float *depth) {
    // World positions are binary32. Bound axis counts to leave at least one
    // mantissa bit for center coordinates within a cell even near the edge.
    constexpr uint32_t coordinate_limit = UINT32_C(1) << (FLT_MANT_DIG - 1);
    if (!columns || !rows || columns > coordinate_limit || rows > coordinate_limit || !isfinite(cell_size) ||
        cell_size < FLT_MIN || uint64_t(columns) * rows >= UINT32_MAX)
        return false;
    const double w = double(columns) * cell_size, d = double(rows) * cell_size;
    if (w > FLT_MAX || d > FLT_MAX)
        return false;
    if (count)
        *count = columns * rows;
    if (width)
        *width = float(w);
    if (depth)
        *depth = float(d);
    return true;
}
bool terrain_vertex_count(const TerrainDefinition &def, uint32_t *count) {
    if (!count || !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr))
        return false;
    const uint64_t vertices = (uint64_t(def.columns) + 1) * (uint64_t(def.rows) + 1);
    if (vertices > UINT32_MAX)
        return false;
    *count = uint32_t(vertices);
    return true;
}
bool terrain_vertex_height(const TerrainDefinition &def, uint32_t x, uint32_t z, float *height) {
    if (!height || x > def.columns || z > def.rows ||
        !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr))
        return false;
    const float h = def.heights ? def.heights[size_t(z) * (size_t(def.columns) + 1) + x] : 0;
    if (!isfinite(h))
        return false;
    *height = h;
    return true;
}
namespace {
struct Heights {
    double a, b, c, d; // (0,0), (0,1), (1,1), (1,0)
};
Heights corners(const TerrainDefinition &def, uint32_t cell) {
    if (!def.heights)
        return {};
    const uint32_t x = cell % def.columns, z = cell / def.columns;
    const size_t stride = size_t(def.columns) + 1;
    const float *p = def.heights + size_t(z) * stride + x;
    return {p[0], p[stride], p[stride + 1], p[1]};
}
bool gradient(Heights h, bool upper, double size, double *dx, double *dz) {
    *dx = (upper ? h.c - h.b : h.d - h.a) / size;
    *dz = (upper ? h.b - h.a : h.c - h.d) / size;
    return isfinite(*dx) && isfinite(*dz);
}
bool normal_for(Heights h, bool upper, double size, float normal[3]) {
    double dx{}, dz{};
    if (!gradient(h, upper, size, &dx, &dz))
        return false;
    const double inv = 1. / sqrt(1. + dx * dx + dz * dz);
    normal[0] = float(-dx * inv); normal[1] = float(inv); normal[2] = float(-dz * inv);
    return true;
}
TerrainDefinition definition(const TerrainMap *m) {
    return {m->columns, m->rows, m->cell_size, m->base, m->heights, m->max_gradient};
}
bool cell_walkable(const TerrainDefinition &def, uint32_t cell) {
    if (!def.heights)
        return true;
    const Heights h = corners(def, cell);
    double dx{}, dz{};
    const double limit = double(def.max_gradient) * def.max_gradient;
    return gradient(h, true, def.cell_size, &dx, &dz) && dx * dx + dz * dz <= limit &&
        gradient(h, false, def.cell_size, &dx, &dz) && dx * dx + dz * dz <= limit;
}
double interpolate(Heights h, double u, double v) {
    return v >= u ? h.a + v*(h.b-h.a) + u*(h.c-h.b) : h.a + u*(h.d-h.a) + v*(h.c-h.d);
}
bool sample(const TerrainDefinition &def, float x, float z, float *height, float normal[3]) {
    if (!height || !isfinite(x) || !isfinite(z))
        return false;
    const double size = def.cell_size, hw = double(def.columns) * size / 2, hd = double(def.rows) * size / 2;
    if (double(x) < -hw || double(x) >= hw || double(z) < -hd || double(z) >= hd)
        return false;
    if (!def.heights) {
        *height = 0;
        if (normal) { normal[0] = normal[2] = 0; normal[1] = 1; }
        return true;
    }
    const double fx = (double(x) + hw) / size, fz = (double(z) + hd) / size;
    const double col = floor(fx), row = floor(fz);
    if (col < 0 || row < 0 || col >= def.columns || row >= def.rows)
        return false;
    const double u = fx - col, v = fz - row;
    const bool upper = v >= u;
    const auto h = corners(def, uint32_t(col) + uint32_t(row) * def.columns);
    const double y = interpolate(h, u, v);
    if (!isfinite(y) || fabs(y) > FLT_MAX || (normal && !normal_for(h, upper, size, normal)))
        return false;
    *height = float(y);
    return true;
}
}
bool terrain_triangle_normal(const TerrainDefinition &def, uint32_t cell, bool upper, float normal[3]) {
    uint32_t count{};
    return normal && terrain_dimensions(def.columns, def.rows, def.cell_size, &count, nullptr, nullptr) &&
        cell < count && normal_for(corners(def, cell), upper, def.cell_size, normal);
}
bool terrain_cell_walkable(const TerrainDefinition &def, uint32_t cell) {
    uint32_t count{};
    return terrain_dimensions(def.columns, def.rows, def.cell_size, &count, nullptr, nullptr) && cell < count &&
        (!def.heights || (isfinite(def.max_gradient) && def.max_gradient > 0)) && cell_walkable(def, cell);
}
bool terrain_sample(const TerrainDefinition &def, float x, float z, float *height, float normal[3]) {
    return terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr) &&
        sample(def, x, z, height, normal);
}
bool map_sample(const TerrainMap *map, float x, float z, float *height, float normal[3]) {
    return map && sample(definition(map), x, z, height, normal);
}
bool terrain_foundation_clear(const TerrainDefinition &def, float x, float z, float width, float depth,
                              float max_height_delta) {
    CellRect rect{};
    if (!isfinite(max_height_delta) || max_height_delta < 0 ||
        !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr) ||
        !rectangle(def.columns, def.rows, def.cell_size, x, z, width, depth, &rect))
        return false;
    if (!def.heights)
        return true;
    const double size = def.cell_size;
    const double left = (double(x) - double(width)/2 + double(def.columns)*size/2)/size;
    const double right = (double(x) + double(width)/2 + double(def.columns)*size/2)/size;
    const double bottom = (double(z) - double(depth)/2 + double(def.rows)*size/2)/size;
    const double top = (double(z) + double(depth)/2 + double(def.rows)*size/2)/size;
    double lo = INFINITY, hi = -INFINITY;
    for (uint32_t row = rect.z0; row < rect.z1; ++row)
        for (uint32_t col = rect.x0; col < rect.x1; ++col) {
            const auto h = corners(def, col + row * def.columns);
            const double u0 = fmax(0.,left-col), u1 = fmin(1.,right-col);
            const double v0 = fmax(0.,bottom-row), v1 = fmin(1.,top-row);
            const double diagonal0 = fmax(u0,v0), diagonal1 = fmin(u1,v1);
            // Within the clipped rectangle, extrema lie at its corners or
            // where the cell's triangle diagonal crosses its boundary.
            const double values[]{interpolate(h,u0,v0),interpolate(h,u0,v1),
                interpolate(h,u1,v0),interpolate(h,u1,v1),
                interpolate(h, diagonal0 <= diagonal1 ? diagonal0 : u0,
                               diagonal0 <= diagonal1 ? diagonal0 : v0),
                interpolate(h, diagonal0 <= diagonal1 ? diagonal1 : u1,
                               diagonal0 <= diagonal1 ? diagonal1 : v1)};
            for (double value : values) {
                if (!isfinite(value)) return false;
                lo = fmin(lo,value); hi = fmax(hi,value);
            }
            if (hi-lo > max_height_delta)
                return false;
        }
    return true;
}
bool map_foundation_clear(const TerrainMap *map, float x, float z, float width, float depth, float delta) {
    return map && terrain_foundation_clear(definition(map), x, z, width, depth, delta);
}
bool terrain_footprint_clear(const TerrainDefinition &def, float x, float z, float width, float depth) {
    CellRect rect{};
    if (!def.costs || !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr) ||
        !rectangle(def.columns, def.rows, def.cell_size, x, z, width, depth, &rect) ||
        !clear(def.costs, nullptr, def.columns, rect))
        return false;
    if (def.heights)
        for (uint32_t zc = rect.z0; zc < rect.z1; ++zc)
            for (uint32_t xc = rect.x0; xc < rect.x1; ++xc)
                if (!terrain_cell_walkable(def, xc + zc * def.columns))
                    return false;
    return true;
}
TerrainMap *map_create(const TerrainDefinition &def, size_t max_bytes) {
    uint32_t count{}, vertices{};
    if (!def.costs || !terrain_dimensions(def.columns, def.rows, def.cell_size, &count, nullptr, nullptr) ||
        max_bytes < sizeof(TerrainMap) ||
        size_t(count) > (max_bytes - sizeof(TerrainMap)) / (2 * sizeof(uint16_t)))
        return nullptr;
    size_t bytes = sizeof(TerrainMap) + size_t(count) * 2 * sizeof(uint16_t);
    if (def.heights) {
        if (!isfinite(def.max_gradient) || def.max_gradient <= 0 ||
            !terrain_vertex_count(def, &vertices) || size_t(vertices) > (max_bytes - bytes) / sizeof(float))
            return nullptr;
        for (uint32_t i = 0; i < vertices; ++i)
            if (!isfinite(def.heights[i]))
                return nullptr;
        bytes += size_t(vertices) * sizeof(float);
    } else if (def.max_gradient != 0)
        return nullptr;
    static_assert(sizeof(TerrainMap) % alignof(float) == 0 && 2 * sizeof(uint16_t) % alignof(float) == 0);
    auto *map = static_cast<TerrainMap *>(malloc(bytes));
    if (!map)
        return nullptr;
    *map = {def.columns, def.rows, count, 0, def.cell_size, identity(), 1, nullptr, nullptr, nullptr,
            def.max_gradient, vertices};
    if (!map->identity) {
        free(map);
        return nullptr;
    }
    map->base = reinterpret_cast<uint16_t *>(map + 1);
    map->overlay = map->base + count;
    if (vertices) {
        map->heights = reinterpret_cast<float *>(map->overlay + count);
        memcpy(map->heights, def.heights, size_t(vertices) * sizeof(float));
    }
    memcpy(map->base, def.costs, size_t(count) * sizeof(uint16_t));
    memset(map->overlay, 0, size_t(count) * sizeof(uint16_t));
    for (uint32_t i = 0; i < count; ++i) {
        if (!cell_walkable(def, i))
            map->base[i] = 0;
        map->weighted_count += map->base[i] > 1;
    }
    return map;
}
void map_destroy(TerrainMap *map) { free(map); }
size_t map_allocated_bytes(const TerrainMap *map) {
    return map ? sizeof(TerrainMap) + size_t(map->count) * 2 * sizeof(uint16_t) +
        size_t(map->vertex_count) * sizeof(float) : 0;
}
uint32_t map_cell_count(const TerrainMap *map) { return map ? map->count : 0; }
uint32_t map_columns(const TerrainMap *map) { return map ? map->columns : 0; }
uint32_t map_rows(const TerrainMap *map) { return map ? map->rows : 0; }
float map_cell_size(const TerrainMap *map) { return map ? map->cell_size : 0; }
float map_width(const TerrainMap *map) { return map ? float(double(map->columns) * map->cell_size) : 0; }
float map_depth(const TerrainMap *map) { return map ? float(double(map->rows) * map->cell_size) : 0; }
uint64_t map_revision(const TerrainMap *map) { return map ? map->revision : 0; }
bool map_world_to_cell(const TerrainMap *map, float x, float z, uint32_t *cell) {
    if (!map || !cell || !isfinite(x) || !isfinite(z))
        return false;
    const double size = map->cell_size, half_w = double(map->columns) * size / 2,
                 half_d = double(map->rows) * size / 2;
    if (double(x) < -half_w || double(x) >= half_w || double(z) < -half_d || double(z) >= half_d)
        return false;
    const double col = floor((double(x) + half_w) / size), row = floor((double(z) + half_d) / size);
    if (col < 0 || row < 0 || col >= map->columns || row >= map->rows)
        return false;
    *cell = uint32_t(col) + uint32_t(row) * map->columns;
    return true;
}
bool map_cell_center(const TerrainMap *map, uint32_t cell, float *x, float *z) {
    if (!map || !x || !z || cell >= map->count)
        return false;
    const double size = map->cell_size;
    *x = float((double(cell % map->columns) + .5 - double(map->columns) / 2) * size);
    *z = float((double(cell / map->columns) + .5 - double(map->rows) / 2) * size);
    return true;
}
bool map_cell_cost(const TerrainMap *map, uint32_t cell, uint16_t *cost) {
    if (!map || !cost || cell >= map->count)
        return false;
    *cost = detail::effective_cost(*map, cell);
    return true;
}
bool map_base_cost(const TerrainMap *map, uint32_t cell, uint16_t *cost) {
    if (!map || !cost || cell >= map->count)
        return false;
    *cost = map->base[cell];
    return true;
}
bool map_set_cost(TerrainMap *map, uint32_t cell, uint16_t cost) {
    if (!map || cell >= map->count || (cost && !cell_walkable(definition(map), cell)))
        return false;
    const uint16_t before = map->base[cell];
    if (before == cost)
        return true;
    if (map->revision == UINT64_MAX)
        return false;
    map->weighted_count -= before > 1;
    map->weighted_count += cost > 1;
    map->base[cell] = cost;
    ++map->revision;
    return true;
}
bool map_footprint_clear(const TerrainMap *map, float x, float z, float width, float depth) {
    CellRect rect{};
    return map && rectangle(map->columns, map->rows, map->cell_size, x, z, width, depth, &rect) &&
           clear(map->base, map->overlay, map->columns, rect);
}
bool map_footprints_share_cells(const TerrainMap *map, float ax, float az, float aw, float ad, float bx,
                                float bz, float bw, float bd) {
    CellRect a{}, b{};
    return map && rectangle(map->columns, map->rows, map->cell_size, ax, az, aw, ad, &a) &&
           rectangle(map->columns, map->rows, map->cell_size, bx, bz, bw, bd, &b) && a.x0 < b.x1 &&
           b.x0 < a.x1 && a.z0 < b.z1 && b.z0 < a.z1;
}
bool map_block_footprint(TerrainMap *map, float x, float z, float width, float depth, bool blocked) {
    CellRect rect{};
    if (!map || map->revision == UINT64_MAX ||
        !rectangle(map->columns, map->rows, map->cell_size, x, z, width, depth, &rect))
        return false;
    for (uint32_t row = rect.z0; row < rect.z1; ++row)
        for (uint32_t col = rect.x0; col < rect.x1; ++col) {
            const uint16_t count = map->overlay[col + row * map->columns];
            if (blocked ? count == UINT16_MAX : !count)
                return false;
        }
    for (uint32_t row = rect.z0; row < rect.z1; ++row)
        for (uint32_t col = rect.x0; col < rect.x1; ++col) {
            auto &count = map->overlay[col + row * map->columns];
            if (blocked)
                ++count;
            else
                --count;
        }
    ++map->revision;
    return true;
}
} // namespace veingine::examples::veinbash
