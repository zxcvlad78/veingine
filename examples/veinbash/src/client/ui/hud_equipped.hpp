#pragma once
#include "veingine/ecs/types.hpp"
#include "veingine/ui/types.hpp"
#include <stddef.h>
namespace veingine::examples::veinbash {
struct InventoryLedger;
namespace client {
struct Client;
// Read-only projection of actual worn resources onto the selected body's HUD.
bool hud_equipped_preview(Client &,ecs::EcsEntity,const InventoryLedger *,ui::UiRect,char *hover,size_t hover_capacity);
}
}
