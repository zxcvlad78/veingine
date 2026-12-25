#pragma once
#include "simulation/surface/stains.hpp"
#include "veingine/assets/loader.hpp"
struct lua_State;
namespace veingine::examples::veinbash {
struct StainKeyDef {char key[128];};
// Cold authored roles for actual terrain geometry. These map native surface
// classes to arbitrary authored material keys; retention is per fluid/surface.
struct StainContent {
    const StainKeyDef *fluids{},*surfaces{};
    uint32_t fluid_count{},surface_count{},ground{},deck{},water{};
    uint32_t subcells{},max_marks{};size_t budget{};
    const surface::StainRule *rules{};uint32_t rule_count{};
};
bool stain_content_valid(const StainContent &);
bool stain_fluid_find(const StainContent &,const char *,uint32_t *);
bool stain_surface_find(const StainContent &,const char *,uint32_t *);
void stain_content_read(lua_State *,int table,assets::AssetArena *,StainContent *);
}
