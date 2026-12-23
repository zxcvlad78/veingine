#pragma once
#include "client/ui/menu_tree.hpp"
namespace veingine::examples::veinbash::client {
struct SettingsPage {
    UserSettings draft{};
    char values[4][32]{},message[128]{};
    ecs::EcsEntity value_nodes[4]{},message_node{};
};
bool settings_page_create(SettingsPage &,MenuTree &,Client &);
enum class SettingsAction:uint8_t {stay,back,error};
SettingsAction settings_page_action(SettingsPage &,MenuTree &,Client &,MenuIntent);
}
