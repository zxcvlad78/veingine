#pragma once
#include "simulation/world/map.hpp"
namespace veingine::examples::veinbash {
struct TerrainMap {
    uint32_t columns, rows, count, weighted_count;
    float cell_size;
    uint64_t identity, revision,occupancy_revision;
    uint16_t *base, *overlay;
    float *heights;
    float max_gradient;
    uint32_t vertex_count;
    bool water_enabled;
    float water_level;
    float *decks; // optional O(1) lookup; NaN means no bridge on this cell
};
namespace detail {
// Exact axis raster using the same grid edge comparisons as all map footprints.
bool axis_cells(uint32_t count,float cell_size,double low,double high,uint32_t *first,uint32_t *end);
inline uint16_t effective_cost(const TerrainMap &m, uint32_t cell) {
    return m.overlay[cell] ? 0 : m.base[cell];
}
} // namespace detail
} // namespace veingine::examples::veinbash
