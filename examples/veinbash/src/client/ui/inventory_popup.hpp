#pragma once
#include <SDL3/SDL_events.h>
#include "veingine/ecs/types.hpp"
#include "veingine/ui/types.hpp"
namespace veingine::examples::veinbash::client {
struct Client;
struct InventoryPopup;
bool inventory_popup_create(Client &);
bool inventory_popup_validate_key(Client &);
void inventory_popup_destroy(Client &);
bool inventory_popup_open(const Client &);
ecs::EcsEntity inventory_popup_subject(Client &);
// Pinned live owned subject of an open modal (not current HUD selection).
// No private or stale target is exposed to the renderer.
ecs::EcsEntity inventory_popup_inspection(const Client &,uint64_t *revision);
bool inventory_popup_event(Client &,const SDL_Event &);
bool inventory_popup_draw(Client &);
enum class InventoryGridProbe:uint8_t {slot,cell,stack,instance,ground,vicinity,storage_item,storage_header,corpse_slot,vicinity_filter,compartments};
bool inventory_popup_grid_point(const Client &,InventoryGridProbe,uint64_t id,ui::UiPoint *,uint64_t bag=0);
bool inventory_popup_smoke(Client &,const char *capture);
}
