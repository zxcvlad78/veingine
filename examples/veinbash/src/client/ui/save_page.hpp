#pragma once
#include "client/app/save_slots.hpp"
#include "client/ui/menu_tree.hpp"
namespace veingine::examples::veinbash::client {
struct SavePage {
    SaveSlot *slots{};uint32_t count{},offset{};bool error{};
    MenuTree tree{};
};
bool save_page_show(SavePage &,Client &,bool previous_failure);
void save_page_close(SavePage &);
MenuIntent save_page_intent(SavePage &,Client &,MenuIntent);
}
