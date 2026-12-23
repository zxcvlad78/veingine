#pragma once
#include "client/app/state.hpp"
#include "client/app/options.hpp"
#include "veingine/loop/callbacks.hpp"

namespace veingine::examples::veinbash::client {
bool init_shell(Client &,const RunOptions &);
bool init_match(Client &,const RunOptions &);
bool apply_settings(Client &,const UserSettings &,const char **error);
void cleanup(Client &);
bool fixed(void *,const loop::LoopTick *);
bool update(void *,const loop::LoopFrame *);
} // namespace veingine::examples::veinbash::client
