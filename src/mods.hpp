#pragma once
#include "simulation.hpp"
namespace rts {
struct LuaVM;
struct LuaMods {
    Array<LuaVM *> scripts;
};
void load_mod(LuaMods &, const char *path, Scenario &, CombatRules &);
void load_mod_source(LuaMods &, const char *name, const char *text, size_t length, Scenario &, CombatRules &);
void mods_before_tick(LuaMods &, Simulation &);
void free_mods(LuaMods &);
} // namespace rts
