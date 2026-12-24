#pragma once
#include "client/ui/menu_tree.hpp"
namespace veingine::examples::veinbash::client {
struct ConnectPage {
    char address[64]{},port[16]{},status[128]{};
    ecs::EcsEntity note{};
    SDL_Window *window{};
    bool unsupported_mods{},failed{};
    uint16_t validated_port{};
};
bool connect_page_show(ConnectPage &,MenuTree &,Client &,bool unsupported_mods);
void connect_page_hide(ConnectPage &,MenuTree &);
MenuIntent connect_page_intent(ConnectPage &,MenuTree &,Client &,MenuIntent);
}
