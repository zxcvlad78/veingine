#pragma once
#include "client/app/state.hpp"
#include "veingine/loop/callbacks.hpp"

namespace veingine::examples::veinbash::client {
uint64_t pace_frame(Client &,SDL_WindowFlags,uint32_t *hz=nullptr);
bool draw(void *,const loop::LoopFrame *);
bool capture(Client &,const char *path);
} // namespace veingine::examples::veinbash::client
