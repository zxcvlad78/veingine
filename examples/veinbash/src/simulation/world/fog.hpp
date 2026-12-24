#pragma once
#include "simulation/world/world.hpp"
#include "veingine/jobs/pool.hpp"
namespace veingine::examples::veinbash {
// Per-player simulation state. Cell centers share the terrain grid. Visibility
// is radial at this stage (not LOS occlusion); explored history survives movement.
enum FogCell : uint8_t { FOG_UNKNOWN, FOG_EXPLORED, FOG_VISIBLE };
struct Fog;
// Optional borrowed JobPool object outlives fog; pool lifetime changes are
// owner-thread synchronized. A closed/larger pool falls back to serial.
// Scratch is budgeted only if the existing auto policy can parallelize.
Fog *fog_create(const World &, const ecs::EcsEntity *players, uint32_t count, size_t budget,jobs::JobPool *pool=nullptr);
void fog_destroy(Fog *);
// sight_scale is the authoritative world environment multiplier, not visual fog.
bool fog_update(Fog *, const World &,float sight_scale=1);
FogCell fog_at(const Fog *, uint32_t player, uint32_t cell);
FogCell fog_point(const Fog *, const World &, uint32_t player, float x, float z);
const uint8_t *fog_cells(const Fog *, uint32_t player);
uint64_t fog_revision(const Fog *, uint32_t player);
size_t fog_bytes(const Fog *);
// Save only discovered cells (visible OR explored) as one bit per cell in
// row-major terrain order, never renderer/visibility caches. Metadata rows
// use the player's stable ID; each row owns one tightly packed bit span.
// Caller verifies the exact authored map/session fingerprint before loading.
struct FogCheckpointRow {uint64_t player;uint32_t columns,rows;};
extern const schema::Schema fog_checkpoint_schema;
bool fog_checkpoint_size(const Fog *,uint32_t *players,size_t *total_bytes);
bool fog_checkpoint_capture(const Fog *,const World &,FogCheckpointRow *,uint32_t count,
                            uint8_t *bits,size_t bytes);
// Unpublished candidate only, all actors and authoritative sight restored.
// Validate complete player IDs/dimensions/tail bits before touching history;
// recompute actual current visibility from the candidate through fog_update's
// shared distance transform, not by accepting serialized visible flags.
bool fog_checkpoint_restore(Fog *,const World &,float sight_scale,const FogCheckpointRow *,uint32_t count,
                            const uint8_t *bits,size_t bytes);
}
