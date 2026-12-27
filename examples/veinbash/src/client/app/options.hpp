#pragma once
#include <stdint.h>
#include "content/session_catalog.hpp"

namespace veingine::examples::veinbash::client {
enum class MenuSmoke:uint8_t {none,start,exit,settings,session,seed,connect,connect_refusal,save,load,load_invalid};
struct RunOptions {
    MenuSmoke menu_smoke{};
    bool inventory_smoke{},debug_smoke{},console_smoke{},smoke{},visible_smoke{},production_smoke{},recruitment_smoke{},crowd_smoke{},profile{},capture_focus{};
    bool combat_smoke{},capture_hq{},orders_smoke{},environment_smoke{};
    float capture_height{};
    uint32_t generation_version{},map_seed{};
    SessionInventoryProfile inventory_profile{};
    uint64_t selection_fingerprint{};
    const char *const *schema_keys{};uint32_t schema_count{}; // borrowed owned launch selection
    char load_slot[64]{};bool load_retry{};
    uint16_t remote_port{};bool remote_retry{},remote_failure{};
    char remote_address[64]{};
    const char *tls_trust{},*tls_name{},*principal{},*ticket_file{};
    const char *motion_prefix{},*cargo_capture{},*ui_capture{},*orders_capture{},*environment_capture{};
    const char *work_capture_prefix{},*resource_capture{},*selection_capture{},*combat_capture{},*capture_path{};
    const char *save_dir{},*settings_path{},*menu_world_capture{},*menu_keyboard_capture{},*menu_bridge_capture{},*equipment_capture{},*stain_capture{};
    const char *catalog{"session_catalog.lua"};
    const char *root{},*asset_pack{},*scenario{"veinbash.lua"},*view{"client.lua"},*match{"match.lua"},*economy{"economy.lua"},*visuals{"visuals.lua"},*environment{"environment.lua"},*audio{"audio.lua"},*impact_fx{"impact_fx.lua"};
};
bool parse_options(int argc,const char *const *argv,RunOptions *);
} // namespace veingine::examples::veinbash::client
