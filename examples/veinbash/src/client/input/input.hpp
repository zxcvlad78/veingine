#pragma once
#include "client/app/state.hpp"
#include "client/ui/hud.hpp"

namespace veingine::examples::veinbash::client {
uint32_t stock_columns(const HudLayout &);
uint32_t stock_capacity(const HudLayout &);
ui::UiRect stock_slot(const HudLayout &,uint32_t);
ecs::EcsEntity displayed_stock(Client &);
uint32_t stock_offset(Client &,const HudLayout &,ecs::EcsEntity);
bool group_bar_visible(const Client &);
uint32_t roster_offset(Client &,const HudLayout &);
bool view_input(Client &,float x,float y,bool right);
void input_event(Client &,const SDL_Event &);
} // namespace veingine::examples::veinbash::client
