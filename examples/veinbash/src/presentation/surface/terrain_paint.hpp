#pragma once
#include "content/content.hpp"
#include "content/shore_control.hpp"
namespace veingine::examples::veinbash {
// Generated linear RGBA8 control map. Each authored path contributes a
// smoothly faded capsule, same centerline/width as traversal cost. Caller owns
// returned native texture bytes; zero means retain procedural material weights.
bool path_control_texture(const Content &,float pixels_per_metre,float edge_fade,
                          uint32_t layer,size_t byte_budget,uint8_t **bytes,size_t *size,
                          float edge_variation=0,float noise_frequency=0);
// Exact dimensions variant for map-cell-aligned presentation textures.
// Reuses identical authored capsule coverage, avoiding ceil(density*extent) drift.
bool path_control_texture_grid(const Content &,uint32_t columns,uint32_t rows,float edge_fade,
                               uint32_t layer,size_t byte_budget,uint8_t **bytes,size_t *size,
                               float edge_variation=0,float noise_frequency=0);

// Merge physical shoreline coverage into the existing four-channel path
// control texture. Existing roads have priority; dry maps are unchanged.
// No new GPU texture, shader fetch, or geometry. Scratch is one u32 per cell.
bool biome_control_apply(const Content &,uint8_t *bytes,size_t size);
bool shore_control_apply(const Content &,const ShoreControl &,size_t total_byte_budget,uint8_t *bytes,size_t size);
}
