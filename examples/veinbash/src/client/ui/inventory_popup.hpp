#pragma once
#include <SDL3/SDL_events.h>
namespace veingine::examples::veinbash::client {
struct Client;
struct InventoryPopup;
bool inventory_popup_create(Client &);
bool inventory_popup_validate_key(Client &);
void inventory_popup_destroy(Client &);
bool inventory_popup_open(const Client &);
bool inventory_popup_event(Client &,const SDL_Event &);
bool inventory_popup_draw(Client &);
bool inventory_popup_smoke(Client &,const char *capture);
}
