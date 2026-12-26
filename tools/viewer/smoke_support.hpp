#pragma once
#include "app.hpp"
// Shared actual SDL input / framebuffer fixtures for the viewer smoke tests.
// Not a second application API or an alternate model state path.
namespace veingine::tools::viewer::smoke_support {
bool click(App &,ecs::EcsEntity);
bool type_field(App &,ecs::EcsEntity,const char *,char *,size_t);
bool search(App &,const char *);
bool capture(App &,const char *,uint64_t *signature=nullptr,bool require_preview=true);
bool select_ready(App &,const char *);
bool key(App &,SDL_Keycode);
}
