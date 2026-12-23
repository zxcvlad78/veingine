#pragma once
#include "veingine/assets/loader.hpp"
#include "content/portrait_settings.hpp"

namespace veingine::examples::veinbash {
struct AppearanceChoice {char group[128],choice[128];};
struct ClientSpawn {
    char definition[128];
    uint32_t owner; // resolved index into the authored player list
    float x, z,body_scale{}; // zero uses race-authored range
    uint64_t appearance_seed{}; // zero uses deterministic spawn sequence
    const AppearanceChoice *appearance{};uint32_t appearance_count{};
};
struct ClientPlayer {
    char id[128], start[128];
    float tint[3];
    bool controlled,place_at_start;
};
struct ClientPalette {
    float clear[3], light[3], ambient[3], ground[3], rough[3], blocked[3], ui_panel[3], ui_accent[3],
        ui_text[3], ui_muted[3], ui_valid[3], ui_warning[3], map_path[3],map_obstacle[3];
};
enum InputControl : uint8_t { CAMERA_LEFT,CAMERA_RIGHT,CAMERA_UP,CAMERA_DOWN,CENTER_CONTROL,FOCUS_CONTROL,STOP_CONTROL,FOUND_CONTROL,INPUT_CONTROL_COUNT };
enum ProductionControl : uint8_t { BUILD_CYCLE, RECIPE_CYCLE, RECIPE_START, CARGO_CYCLE, RECRUIT_CYCLE, RECRUIT_START, RECRUIT_CANCEL, TOOL_CYCLE, EQUIP_TOOL, LOGISTICS_RETRY, ATTACK_CONTROL, MOVE_CONTROL, GATHER_CONTROL, PRODUCTION_CONTROL_COUNT };
enum HudAction : uint8_t {
    HUD_MOVE,HUD_STOP,HUD_BUILD,HUD_RECIPE,HUD_START_RECIPE,
    HUD_TRAIN,HUD_START_TRAIN,HUD_CANCEL_TRAIN,HUD_TOOL,HUD_EQUIP,
    HUD_HAUL,HUD_RETRY,HUD_FOUND,HUD_CARGO,HUD_CENTER,HUD_ATTACK,HUD_GATHER,HUD_CONSTRUCT,HUD_FOCUS,HUD_ACTION_COUNT
};
enum HudFrame : uint8_t { HUD_PANEL,HUD_HRAIL,HUD_VRAIL,HUD_TL,HUD_TR,HUD_BL,HUD_BR,HUD_SLOT,HUD_FRAME_COUNT };
struct HudIcon { char key[128]; uint32_t tile; };
enum CursorRole : uint8_t { CURSOR_DEFAULT,CURSOR_MOVE,CURSOR_GATHER,CURSOR_WOOD,CURSOR_ORE,CURSOR_CONSTRUCT,CURSOR_HAUL,CURSOR_INSPECT,CURSOR_INVALID,CURSOR_ATTACK,CURSOR_COUNT };
struct CursorArt { char paths[CURSOR_COUNT][128]; uint32_t hot_x,hot_y; const HudIcon *tools; uint32_t tool_count; };
struct HudArt {
    char atlas[256];
    uint32_t columns,rows,tile_size,padding,frame[HUD_FRAME_COUNT],actions[HUD_ACTION_COUNT],population,fallback;
    const HudIcon *resource_icons,*actor_icons,*building_icons;
    uint32_t resource_count,actor_count,building_count;
};
inline constexpr uint32_t max_control_groups=16; // bounded hotkey storage
struct ClientConfig {
    char title[128], scenario_title[128], font[128], input[INPUT_CONTROL_COUNT][32], production_input[PRODUCTION_CONTROL_COUNT][32];
    char group_input[max_control_groups][32];
    uint32_t group_count, group_double_click_ms, order_queue_capacity,order_queue_budget_mib;
    float detour_near_metres,detour_max_metres;
    float edge_pan_pixels, order_marker_seconds, placement_snap_radius,placement_grid_radius,selection_ring_padding,selection_ring_width;
    char snap_toggle_input[32];bool placement_snap_enabled;
    float camera_height, camera_pitch, camera_fov, min_height, max_height, camera_speed, zoom_step,
        drag_threshold, pick_radius;
    uint32_t window_width, window_height, hud_height, map_side, header_height;
    uint32_t tick_hz, frame_hz, background_frame_hz, max_catchup, route_count, flow_budget_mib, terrain_budget_mib;
    uint32_t workers, job_grain, job_min_items, job_min_cost, estimated_move_cost;
    uint32_t inventory_stacks, inventory_terms, inventory_budget_mib, economy_budget_mib, construction_limit, actor_limit;
    uint32_t shadow_resolution, shadow_pcf, ao_samples, terrain_texture_cells;
    float exposure, ao_radius, ao_strength, ao_bias, sun_intensity;
    float sky[3], bounce[3], rim[3], fog[3], sun_rotation[4];
    float rim_strength, rim_power, fog_density, fog_falloff, fog_base;
    float shadow_extent, shadow_depth, shadow_bias,shadow_caster_margin;
    uint32_t fog_budget_mib;
    float fog_memory_darkness;
    ClientPalette colors;
    HudArt hud_art;
    CursorArt cursor_art;
    PortraitSettings portrait;
    const ClientSpawn *spawns;
    const ClientPlayer *players;
    uint32_t spawn_count, player_count, local_player;
};
// Client data is independent of the authoritative Content schema. Loader parses
// a restricted Lua configuration once into an arena; no file reading in client.
assets::AssetLoader client_config_loader();
} // namespace veingine::examples::veinbash
