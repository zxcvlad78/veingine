#pragma once
#include "client/app/state.hpp"
#include "client/ui/hud.hpp"

namespace veingine::examples::veinbash::client {
uint32_t stock_columns(const HudLayout &);
uint32_t stock_capacity(const HudLayout &);
ui::UiRect stock_slot(const HudLayout &,uint32_t);
ecs::EcsEntity displayed_stock(Client &);
struct StockPage {InventoryTotals totals{};uint32_t offset{},count{},capacity{};};
// Preparing the presented page publishes the row identities in the same scratch.
// Any other stock read invalidates the snapshot; click never refreshes it.
bool read_stock(Client &,ecs::EcsEntity,InventoryTotals *);
bool present_stock_page(Client &,const HudLayout &,ecs::EcsEntity,StockPage *);
bool group_bar_visible(const Client &);
uint32_t roster_offset(Client &,const HudLayout &);
bool view_input(Client &,float x,float y,bool right);
void input_event(Client &,const SDL_Event &);
} // namespace veingine::examples::veinbash::client
