#pragma once
#include "client/ui/menu_tree.hpp"
#include "client/ui/session_selection.hpp"

namespace veingine::examples::veinbash::client {
struct SessionPage {
    SessionSelection selection{};
    MenuTree tree{};
    char (*labels)[1280]{};
    char status_text[1280]{};
    uint32_t map_offset{},mod_offset{},label_capacity{};
    bool mods{},allow_load{};
    char seed_bytes[16]{}; // uint32 decimal and limited invalid draft
    ecs::EcsEntity seed_field{},status_node{};
    SDL_Window *text_window{};
    bool seed_valid{true};
    SessionResolveStatus status{SESSION_RESOLVE_OK};
};
// Controller owns one page for the menu lifetime. Hide only destroys the
// retained page tree, preserving selected map/mod choices on Back.
bool session_page_open(SessionPage &,Client &,const SessionCatalog &);
bool session_page_show(SessionPage &,Client &);
void session_page_hide(SessionPage &);
void session_page_close(SessionPage &);
// Handles page intents, returns start/back/quit/error to shared controller.
// Selection conflict rolls back and remains on page with an authored reason.
MenuIntent session_page_intent(SessionPage &,Client &,MenuIntent);
}
