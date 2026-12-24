#pragma once
#include <stdint.h>
struct lua_State;
namespace veingine::examples::veinbash {
// North/south channel in grid units. Deck uses exact authored grid edges and
// elevation; terrain below it remains physically flooded.
struct SeededRiver {
    bool enabled{},natural{};
    uint32_t center{},crossing{},span{},lane{},bank{},meander{},period{},fade{},approach{};
    float water{},depth{},deck{};
    float natural_half{},natural_bank{},width_variation{};
    uint32_t transition{};
};
void seeded_river_read(lua_State *,int,uint32_t version,uint32_t columns,uint32_t rows,float size,float relief,float gradient,float path_width,SeededRiver *);
double seeded_river_height(const SeededRiver &,uint32_t seed,uint32_t x,uint32_t z,double dry);
uint16_t seeded_river_moisture(const SeededRiver &,uint32_t seed,uint32_t x,uint32_t z);
bool seeded_river_near_bank(const SeededRiver &,uint32_t seed,uint32_t x,uint32_t z,float band_cells);
bool seeded_river_slot_clear(const SeededRiver &,uint32_t x,uint32_t slot);
void seeded_river_emit(lua_State *,int,const SeededRiver &,uint16_t deck_cost);
}
