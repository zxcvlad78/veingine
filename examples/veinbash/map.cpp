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
bool terrain_footprint_clear(const TerrainDefinition &def, float x, float z, float width, float depth) {
    CellRect rect{};
    return def.costs && terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr) &&
           rectangle(def.columns, def.rows, def.cell_size, x, z, width, depth, &rect) &&
           clear(def.costs, nullptr, def.columns, rect);
}
TerrainMap *map_create(const TerrainDefinition &def, size_t max_bytes) {
    uint32_t count{};
    if (!def.costs || !terrain_dimensions(def.columns, def.rows, def.cell_size, &count, nullptr, nullptr) ||
        max_bytes < sizeof(TerrainMap) ||
        size_t(count) > (max_bytes - sizeof(TerrainMap)) / (2 * sizeof(uint16_t)))
        return nullptr;
    auto *map = static_cast<TerrainMap *>(malloc(sizeof(TerrainMap) + size_t(count) * 2 * sizeof(uint16_t)));
    if (!map)
        return nullptr;
    *map = {def.columns, def.rows, count, 0, def.cell_size, identity(), 1, nullptr, nullptr};
    if (!map->identity) {
        free(map);
        return nullptr;
    }
    map->base = reinterpret_cast<uint16_t *>(map + 1);
    map->overlay = map->base + count;
    memcpy(map->base, def.costs, size_t(count) * sizeof(uint16_t));
    memset(map->overlay, 0, size_t(count) * sizeof(uint16_t));
    for (uint32_t i = 0; i < count; ++i)
        map->weighted_count += map->base[i] > 1;
    return map;
}
void map_destroy(TerrainMap *map) { free(map); }
size_t map_allocated_bytes(const TerrainMap *map) {
    return map ? sizeof(TerrainMap) + size_t(map->count) * 2 * sizeof(uint16_t) : 0;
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
    if (!map || cell >= map->count)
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
