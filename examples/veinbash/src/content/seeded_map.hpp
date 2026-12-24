#pragma once
#include "content/content.hpp"
struct lua_State;
namespace veingine::examples::veinbash {
// Content-only native constructor. Emits the same version-3 map table as
// hand-authored scenarios; no second terrain, ECS or presentation authority.
void seeded_map_register(lua_State *,const ContentLimits *);
void seeded_map_validate(lua_State *,const Content &,const ContentLimits &);
}
