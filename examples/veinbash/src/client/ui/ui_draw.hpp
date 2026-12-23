#pragma once
#include "client/app/state.hpp"

namespace veingine::examples::veinbash::client {
void text(Client &,float x,float y,const char *,ui::UiColor,float scale=.8f);
void tile(Client &,ui::UiRect,ui::UiColor fill,ui::UiColor edge);
bool update_minimap_marks(Client &);
void minimap_viewport(Client &,ui::UiRect,ui::UiColor);
void world_overlay(Client &);
bool hud(Client &);
} // namespace veingine::examples::veinbash::client
