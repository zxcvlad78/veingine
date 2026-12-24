#pragma once
#include <stdint.h>
#include <stddef.h>
struct lua_State;
namespace veingine::examples::veinbash {
struct ContentLimits;
struct BiomeClimate {
    uint16_t elevation{};
    uint16_t shore{};
};
using BiomeClimateSample=BiomeClimate (*)(const void *,uint32_t,uint32_t);
struct BiomeProfile;
struct BiomeCell {
    uint16_t profile;
    uint8_t surface[4];
};
struct SeededBiome {
    const BiomeProfile *profiles{};
    const uint16_t *weights{};
    const BiomeCell *cells{};
    uint32_t columns{},rows{},profile_count{},vegetation_count{},cover_count{};
    uint8_t surface_strength{};
};
// Temporary Lua-owned cold data. The row-major four surface bytes are
// copied into the existing map table; selected profiles drive real placement.
SeededBiome seeded_biome_build(lua_State *,int table,const ContentLimits &,uint32_t seed,
                               uint32_t columns,uint32_t rows,uint32_t vegetation_count,uint32_t cover_count,
                               BiomeClimateSample,const void *);
void seeded_biome_emit_surface(lua_State *,int map,const SeededBiome &);
bool seeded_biome_choose(const SeededBiome &,uint32_t seed,uint32_t x,uint32_t z,bool groundcover,uint32_t *index);
}
