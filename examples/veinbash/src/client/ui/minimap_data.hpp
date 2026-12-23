#pragma once
#include "content/content.hpp"
#include "content/client_config.hpp"
#include "simulation/world/fog.hpp"
namespace veingine::examples::veinbash {
// Read-only authored terrain base from actual height/normal fields, physical
// water/deck cells, path capsules and permanent object footprints. Resource
// deposits are intentionally separate live markers (can become depleted).
// Exact native RGBA8 dimensions equal terrain columns/rows; caller frees bytes.
bool minimap_base_data(const Content &,const ClientPalette &,const float water[3],size_t byte_budget,uint8_t **bytes,size_t *size);
// Apply marker into caller-owned per-cell RGBA8 layer; alpha doubles as order
// priority. Optional fog memory is a real FogCell array, never hidden stock.
// A marker in unknown cells is omitted and explored cells are dimmed. A null
// fog array is used for owned actors/structures, always known to their owner.
bool minimap_stamp(const TerrainDefinition &,uint8_t *rgba,size_t bytes,TerrainCellRect,const float rgb[3],
                   uint8_t priority,const uint8_t *fog,float memory_darkness);
} // namespace veingine::examples::veinbash
