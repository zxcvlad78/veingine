#pragma once
#include "client/app/state.hpp"
#include "veingine/loop/callbacks.hpp"

namespace veingine::examples::veinbash::client {
bool draw(void *,const loop::LoopFrame *);
bool capture(Client &,const char *path);
} // namespace veingine::examples::veinbash::client
