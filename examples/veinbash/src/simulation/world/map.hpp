#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::examples::veinbash {
// An authored horizontal elevated crossing, expressed in integer terrain cells.
// The upper X/Z edges are exclusive; along_x selects the two required dry
// approaches. Deck height is the actual walk surface in metres.
struct BridgeDef {
    uint32_t x0, z0, x1, z1;
    float height;
    uint16_t cost;
    bool along_x;
};
// Immutable authored terrain. Row-major costs: cell = x + z * columns.
// Zero is blocked, positive values are relative costs to enter the cell.
struct TerrainDefinition {
    uint32_t columns, rows;
    float cell_size;
    const uint16_t *costs;
    const float *heights{}; // vertices, row-major (columns+1)*(rows+1), metres
    float max_gradient{}; // rise/run; positive finite when heights are present
    bool water_enabled{};
    float water_level{};
    const BridgeDef *bridges{};
    uint32_t bridge_count{};
};
// Exact positive-area footprint raster shared by world navigation and presentation.
struct TerrainCellRect {uint32_t x0,z0,x1,z1;}; // upper bounds exclusive
bool terrain_footprint_cells(const TerrainDefinition &,float x,float z,float width,float depth,TerrainCellRect *);
bool terrain_dimensions(uint32_t columns, uint32_t rows, float cell_size, uint32_t *count, float *width,
                        float *depth);
// All triangles use the (0,0) to (1,1) diagonal, first triangle z>=x.
bool terrain_vertex_count(const TerrainDefinition &, uint32_t *count);
bool terrain_vertex_height(const TerrainDefinition &, uint32_t x, uint32_t z, float *height);
bool terrain_triangle_normal(const TerrainDefinition &, uint32_t cell, bool upper, float normal[3]);
// Raw ground flooding (any vertex strictly below the datum), ignoring decks.
bool terrain_cell_flooded(const TerrainDefinition &, uint32_t cell);
bool terrain_bridge_rect(const TerrainDefinition &, const BridgeDef &, float *x0, float *z0,
                         float *x1, float *z1);
// Physical surface passability, excluding authored/dynamic costs. Decks
// supersede ground slope/flooding; call on a validated definition.
bool terrain_cell_walkable(const TerrainDefinition &, uint32_t cell);
// Validate all ground/bridge data and write effective terrain costs. Input
// and output may be the same array; no allocation, no writes on failure.
bool terrain_apply_surface_costs(const TerrainDefinition &, uint16_t *out);
// Raw heightfield, not the overlaid walk surface; use map_sample for actors.
bool terrain_sample(const TerrainDefinition &, float x, float z, float *height, float normal[3] = nullptr);
bool terrain_foundation_clear(const TerrainDefinition &, float x, float z, float width, float depth, float max_height_delta);
bool terrain_footprint_clear(const TerrainDefinition &, float x, float z, float width, float depth);

// One owner-thread resource per simulation world, not a component per actor.
// Starts from immutable terrain; dynamic blockage is a separate refcounted
// overlay. Read queries require no allocations/locks, and can be concurrent
// during a read-only phase; effective cost changes invalidate built flows.
struct TerrainMap;
bool map_sample(const TerrainMap *, float x, float z, float *height, float normal[3] = nullptr);
// Point on the effective traversable surface, including current terrain overlay.
// Fails for blocked/out-of-map/nonfinite points; no output mutation on failure.
bool map_sample_walkable(const TerrainMap *,float x,float z,float *height);
TerrainMap *map_create(const TerrainDefinition &, size_t max_bytes);
void map_destroy(TerrainMap *);
size_t map_allocated_bytes(const TerrainMap *); // requested object and cell arrays
uint32_t map_cell_count(const TerrainMap *);
uint32_t map_columns(const TerrainMap *);
uint32_t map_rows(const TerrainMap *);
float map_cell_size(const TerrainMap *);
float map_width(const TerrainMap *);
float map_depth(const TerrainMap *);
uint64_t map_revision(const TerrainMap *);
// Centered coordinates; min edges inclusive, max edges exclusive.
bool map_world_to_cell(const TerrainMap *, float x, float z, uint32_t *cell);
bool map_cell_center(const TerrainMap *, uint32_t cell, float *x, float *z);
bool map_cell_cost(const TerrainMap *, uint32_t cell, uint16_t *cost); // effective
bool map_base_cost(const TerrainMap *, uint32_t cell, uint16_t *cost);
bool map_set_cost(TerrainMap *, uint32_t cell, uint16_t cost);
// Positive-area footprint intersections; touching blocked edges is allowed.
bool map_foundation_clear(const TerrainMap *, float x, float z, float width, float depth, float max_height_delta);
// Direct binary64 bounds from actual movement endpoints. Positive-area
// overlap only; exact contact with blocked cell or map boundary is allowed.
bool map_bounds_clear(const TerrainMap *,double left,double bottom,double right,double top);
bool map_footprint_clear(const TerrainMap *, float x, float z, float width, float depth);
// True when two valid in-map rectangles rasterize to any shared grid cell,
// even if their continuous footprints do not touch.
bool map_footprints_share_cells(const TerrainMap *, float ax, float az, float aw, float ad, float bx,
                                float bz, float bw, float bd);
// Rasterize an installed footprint once; retain this exact rectangle in its
// ECS owner. Native relocation must release the old raster, not recalculate it
// from the entity's possibly changed Transform.
bool map_footprint_cells(const TerrainMap *,float x,float z,float width,float depth,TerrainCellRect *);
bool map_occupancy_count(const TerrainMap *,uint32_t cell,uint16_t *out);
// An owner-thread prepared transaction. Fields are read-only to callers;
// commit verifies map identity, terrain revision and overlay-count revision.
// A count-only change can invalidate a transaction without invalidating paths.
struct MapOccupancyChange {
    TerrainCellRect previous{},next{};
    uint64_t map_identity{},terrain_revision{},occupancy_revision{};
    bool had_previous{},has_next{},changed{},effective_changed{};
};
// Null previous = install; null next = release. Both present = replace;
// intersection cells keep their existing count. Both null = no-op. No write
// on failure, including output. Old raster ownership is the caller's duty.
bool map_prepare_occupancy_change(const TerrainMap *,const TerrainCellRect *previous,
                                  const TerrainCellRect *next,MapOccupancyChange *out);
bool map_commit_occupancy_change(TerrainMap *,const MapOccupancyChange &);
bool map_replace_occupancy(TerrainMap *,const TerrainCellRect *previous,const TerrainCellRect *next);
// Block/unblock all intersected cells atomically, retaining underlying costs.
// Each successful block must be paired with the same rectangle on removal;
// overlapping owners contribute independent counts and cannot erase terrain.
bool map_block_footprint(TerrainMap *, float x, float z, float width, float depth, bool blocked);
} // namespace veingine::examples::veinbash
