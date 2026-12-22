#pragma once
#include "map.hpp"
namespace veingine::examples::veinbash {
struct TerrainMap {
    uint32_t columns, rows, count, weighted_count;
    float cell_size;
    uint64_t identity, revision;
    uint16_t *base, *overlay;
    float *heights;
    float max_gradient;
    uint32_t vertex_count;
};
namespace detail {
inline uint16_t effective_cost(const TerrainMap &m, uint32_t cell) {
    return m.overlay[cell] ? 0 : m.base[cell];
}
} // namespace detail
} // namespace veingine::examples::veinbash
