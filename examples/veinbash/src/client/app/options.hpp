#pragma once
#include <stdint.h>

namespace veingine::examples::veinbash::client {
enum class MenuSmoke:uint8_t {none,start,exit,settings,session};
struct RunOptions {
    MenuSmoke menu_smoke{};
    bool console_smoke{},smoke{},visible_smoke{},production_smoke{},recruitment_smoke{},crowd_smoke{},profile{},capture_focus{};
    bool combat_smoke{},capture_hq{},orders_smoke{},environment_smoke{};
    float capture_height{};
    const char *motion_prefix{},*cargo_capture{},*ui_capture{},*orders_capture{},*environment_capture{};
    const char *work_capture_prefix{},*resource_capture{},*selection_capture{},*combat_capture{},*capture_path{};
    const char *settings_path{};
    const char *catalog{"session_catalog.lua"};
    const char *root{},*asset_pack{},*scenario{"veinbash.lua"},*view{"client.lua"},*match{"match.lua"},*economy{"economy.lua"},*visuals{"visuals.lua"},*environment{"environment.lua"},*audio{"audio.lua"},*impact_fx{"impact_fx.lua"};
};
bool parse_options(int argc,const char *const *argv,RunOptions *);
} // namespace veingine::examples::veinbash::client
