#pragma once
#include "simulation/world/world.hpp"
namespace veingine::examples::veinbash {
// Per-player simulation state. Cell centers share the terrain grid. Visibility
// is radial at this stage (not LOS occlusion); explored history survives movement.
enum FogCell : uint8_t { FOG_UNKNOWN, FOG_EXPLORED, FOG_VISIBLE };
struct Fog;
Fog *fog_create(const World &, const ecs::EcsEntity *players, uint32_t count, size_t budget);
void fog_destroy(Fog *);
// sight_scale is the authoritative world environment multiplier, not visual fog.
bool fog_update(Fog *, const World &,float sight_scale=1);
FogCell fog_at(const Fog *, uint32_t player, uint32_t cell);
FogCell fog_point(const Fog *, const World &, uint32_t player, float x, float z);
const uint8_t *fog_cells(const Fog *, uint32_t player);
uint64_t fog_revision(const Fog *, uint32_t player);
size_t fog_bytes(const Fog *);
}
