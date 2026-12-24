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
// Derived exact ordered marker input, never authoritative entity/stock data.
// Static prefix (resources/buildings), dynamic suffix (actors) preserve the
// original draw order and equal-priority overwrite semantics.
constexpr uint8_t minimap_entity_priority(bool friendly,bool building){return uint8_t(176+unsigned(friendly)*40+unsigned(building)*39);}
bool minimap_cell_rect(const TerrainDefinition &,uint32_t cell,TerrainCellRect *);
struct MinimapMarker {TerrainCellRect rect;float rgb[3];uint8_t priority;bool fog;};
struct MinimapMarkerCache {
    MinimapMarker *records{};size_t count{},capacity{},limit{},cursor{},static_count{},next_static_count{};
    uint64_t fog_revision{},observed_records{},compositions{};
    float memory_darkness{};bool open{},dirty{true},fog_sensitive{},next_fog_sensitive{};
};
// Lazy geometric growth up to both the explicit marker and byte budgets. No
// growth after a steady-state high-water mark, no per-cell extra map buffer.
bool minimap_markers_init(MinimapMarkerCache *,size_t max_records,size_t byte_budget);
void minimap_markers_destroy(MinimapMarkerCache *);
bool minimap_markers_begin(MinimapMarkerCache *);
bool minimap_markers_add(MinimapMarkerCache *,const MinimapMarker &);
bool minimap_markers_static_end(MinimapMarkerCache *);
bool minimap_markers_end(MinimapMarkerCache *,uint64_t fog_revision,float memory_darkness);
// Call only for dirty inputs. Caller still compares exact pixels to avoid
// redundant GPU upload, then acknowledges successful upload/no pixel change.
bool minimap_markers_compose(MinimapMarkerCache *,const TerrainDefinition &,uint8_t *rgba,size_t bytes,const uint8_t *fog);
void minimap_markers_accept(MinimapMarkerCache *);
} // namespace veingine::examples::veinbash
