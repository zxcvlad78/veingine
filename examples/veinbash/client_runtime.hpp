#pragma once
#include "client_state.hpp"
#include "client_options.hpp"
#include "veingine/loop/callbacks.hpp"

namespace veingine::examples::veinbash::client {
bool init(Client &,const RunOptions &);
void cleanup(Client &);
bool fixed(void *,const loop::LoopTick *);
bool update(void *,const loop::LoopFrame *);
} // namespace veingine::examples::veinbash::client
