#pragma once
#include "content/session_catalog.hpp"
#include "veingine/assets/loader.hpp"
#include "veingine/ecs/world.hpp"
#include "content/portrait_settings.hpp"
#include "content/console_settings.hpp"

namespace veingine::examples::veinbash {
struct MatchConfig;
struct Content;
// Resident view assets determine these counts before any ECS allocation.
struct PresentationAssetCounts {
    uint32_t actor_entities, deposits, scenery, bridges, audio_emitters;
    bool water;
};
struct ClientPlayerColor {char id[128];float tint[3];};
struct ClientPalette {
    float clear[3], light[3], ambient[3], ground[3], rough[3], blocked[3], ui_panel[3], ui_accent[3],
        ui_text[3], ui_muted[3], ui_valid[3], ui_warning[3], map_path[3],map_obstacle[3];
};
enum InputControl : uint8_t { CAMERA_LEFT,CAMERA_RIGHT,CAMERA_UP,CAMERA_DOWN,INPUT_CONTROL_COUNT };
enum HudAction : uint8_t {
    HUD_MOVE,HUD_STOP,HUD_BUILD,HUD_RECIPE,HUD_START_RECIPE,
    HUD_TRAIN,HUD_START_TRAIN,HUD_CANCEL_TRAIN,HUD_TOOL,HUD_EQUIP,
    HUD_HAUL,HUD_RETRY,HUD_FOUND,HUD_CARGO,HUD_CENTER,HUD_ATTACK,HUD_GATHER,HUD_CONSTRUCT,HUD_FOCUS,HUD_CANCEL_RECIPE,HUD_ACTION_COUNT
};
// Temporary native UI intent adapter. Metadata belongs to the authored keyed
// rows, not parallel positional icon/label/input arrays. Local UI keys are not
// portable simulation commands; arbitrary ability rows follow that registry.
struct HudActionMeta {char label[64],help[256],hint[32];uint32_t tile;bool keyboard,present;};
const char *hud_action_key(HudAction);
bool hud_action_find(const char *key,HudAction *out);
enum HudFrame : uint8_t { HUD_PANEL,HUD_HRAIL,HUD_VRAIL,HUD_TL,HUD_TR,HUD_BL,HUD_BR,HUD_SLOT,HUD_FRAME_COUNT };
struct HudIcon { char key[128]; uint32_t tile; };
struct HudResourcePin {char key[128];};
enum CursorRole : uint8_t { CURSOR_DEFAULT,CURSOR_MOVE,CURSOR_GATHER,CURSOR_WOOD,CURSOR_ORE,CURSOR_CONSTRUCT,CURSOR_HAUL,CURSOR_INSPECT,CURSOR_INVALID,CURSOR_ATTACK,CURSOR_COUNT };
struct CursorArt { char paths[CURSOR_COUNT][128]; uint32_t hot_x,hot_y; const HudIcon *tools; uint32_t tool_count; };
struct HudPresentationStyle {
    uint32_t command_width_percent{},command_max_px{},command_columns{},command_label_min_px{};
    uint32_t portrait_max_px{},clock_width{},population_width{},resource_cell_width{},help_width{},help_font{};
    bool present{};
};
struct HudArt {
    char atlas[256];
    uint32_t columns,rows,tile_size,padding,frame[HUD_FRAME_COUNT],population,fallback;
    const HudIcon *resource_icons,*actor_icons,*building_icons;
    uint32_t resource_count,actor_count,building_count;
    const HudResourcePin *top_resources;uint32_t top_resource_count;
};
inline constexpr uint32_t max_control_groups=16; // bounded hotkey storage
inline constexpr uint32_t minimum_foreground_fps=20,maximum_foreground_fps=60;
struct SettingsHelp {
    char foreground[256],background[256],volume[256],fullscreen[256];
    uint32_t delay_ms,font,padding,border,spacing;
    bool present;
};
struct MainMenuStyle {
    char title[64],start[64],exit[64],settings[64],connect[64],background[256];
    char connect_title[64],address_label[64],port_label[64],connect_scope[128],connect_invalid[128],connect_mods[128],connect_failed[128],connect_button[64],connect_host[64];
    uint32_t connect_height;
    char settings_title[64],foreground_label[64],background_label[64],volume_label[64],fullscreen_label[64],apply_label[64],cancel_label[64];
    uint32_t settings_height,settings_row_height,settings_font,settings_step,volume_step;
    SettingsHelp settings_help;
    uint32_t width_percent,max_width,height,padding,frame_border,gap,title_height,map_height,button_height;
    uint32_t title_font,map_font,button_font;
};
struct SessionMenuStyle {
    char maps[64],mods[64],back[64],launch[64],previous[64],next[64],empty[96];
    char selected[32],enabled[32],required[32],disabled[32];
    char seed_label[64],seed_invalid[128];
    char result[SESSION_RESOLVE_LIMIT+1][128];
    uint32_t height,rows,title_height,tabs_height,row_height,nav_height,status_height,font,status_font;
};
struct SaveMenuSettings {
    char directory[64],load[64],title[64],empty[128],help[128],failed[128];
    uint32_t file_mib,scratch_mib,rows,slots;
    bool enabled{};
};
struct InventoryPopupStyle {
    char input[32],open[64],title[64],close[64],equip[64],unequip[64],hint[160],carried[64],equipment[64],empty[64];
    uint32_t width_percent,max_width,height_percent,max_height,padding,gap,row_height,font_size,frame_border,storage_max_width,storage_max_height,drag_threshold,drag_preview_size,drag_target_percent;
    bool present{};
    struct Physical {
        char vicinity[64],read_only[160],body_load[64],capacity[64],corpse[32];uint32_t portrait_size{};bool present{};
        PortraitInspectionSettings inspect{};
        // Optional three-pane, uniform equipment cards; no gameplay fields.
        struct Layout {
            char character[64],no_storage[96],all[24],ground[24],bodies[24],storage[24];
            uint32_t vicinity_weight{},character_weight{},equipment_weight{},slot_columns{},slot_min_width{},slot_height{},slot_icon{},slot_visible_rows{};
            bool present{};
        } layout{};
        struct Grid {char heading[64],unavailable[96],hint[128],rotate_input[32],fits[64],blocked[64];uint32_t max_cells{},cell_px{},min_cell_px{},height_percent{};bool present{};
            struct Quantity {char input[32],title[64],confirm[64],cancel[64],invalid[64];uint32_t width{};bool present{};} quantity{};
        } grid{};
    } physical{};
};
// Single supported logical viewport floor for native startup, resizing and
// HUD/UI regression checks. Defaults remain separately authored.
inline constexpr int client_min_window_width=960,client_min_window_height=540;
// Authored camera-relative split depths. Absence (count==0) preserves the
// existing single light volume. The config has a bounded four-tile budget.
inline constexpr uint32_t client_shadow_cascade_limit=4;
struct ClientShadowCascades {
    uint32_t count{};
    float target_distance_ratios[client_shadow_cascade_limit]{};
    float caster_extension{},margin{};
    bool stabilize{};
    struct { float world_bias{},max_correction{};bool enabled{}; } receiver_plane{};
    float transition_fraction{};
};
struct ClientConfig {
    InventoryPopupStyle inventory_popup;
    SaveMenuSettings saves;
    ConsoleSettings console;
    MainMenuStyle menu;
    SessionMenuStyle session_menu;
    char title[128], scenario_title[128], font[128], input[INPUT_CONTROL_COUNT][32];
    HudActionMeta actions[HUD_ACTION_COUNT];
    HudAction action_order[HUD_ACTION_COUNT];
    uint32_t action_count;
    char group_input[max_control_groups][32];
    uint32_t group_count,group_double_click_ms;
    float edge_pan_pixels, order_marker_seconds, placement_snap_radius,placement_grid_radius,selection_ring_padding,selection_ring_width;
    char snap_toggle_input[32];bool placement_snap_enabled;
    float camera_height, camera_pitch, camera_fov, min_height, max_height, camera_speed, zoom_step,
        drag_threshold, pick_radius;
    uint32_t window_width, window_height, hud_height, map_side, header_height;
    uint32_t frame_hz,background_frame_hz,max_catchup;
    ecs::EcsConfig presentation_limits; // max_entities is a ceiling, not the allocated size
    uint32_t shadow_resolution, shadow_pcf, ao_samples, terrain_texture_cells;
    float exposure, ao_radius, ao_strength, ao_bias, sun_intensity;
    float sky[3], bounce[3], rim[3], fog[3], sun_rotation[4];
    float rim_strength, rim_power, fog_density, fog_falloff, fog_base;
    float shadow_extent, shadow_depth, shadow_bias,shadow_caster_margin;
    ClientShadowCascades shadow_cascades;
    float fog_memory_darkness;
    ClientPalette colors;
    HudArt hud_art;
    HudPresentationStyle hud_presentation;
    CursorArt cursor_art;
    PortraitSettings portrait;
    char local_player_id[128];
    const ClientPlayerColor *player_colors;
    uint32_t color_count;
};
// Client data is independent of the authoritative Content schema. Loader parses
// a restricted Lua configuration once into an arena; no file reading in client.
assets::AssetLoader client_config_loader();
// Nominal foreground/background pacing must fit the actual integer-ns catch-up budget.
// Resolve the exact safe view entity bound using lifetime match quotas and
// loaded visual counts. Authored view limits do not alter the match config.
// Failure leaves output untouched.
uint32_t client_ground_capacity(const MatchConfig &,const Content &);
bool client_presentation_config(const ClientConfig &,const MatchConfig &,const Content &,PresentationAssetCounts,ecs::EcsConfig *out);
bool client_pacing_valid(uint32_t foreground,uint32_t background,uint32_t max_catchup,uint64_t step_ns);
bool client_pacing_valid(const ClientConfig &,const MatchConfig &);
bool client_view_bind(const ClientConfig &,const MatchConfig &,uint32_t *local_player);
} // namespace veingine::examples::veinbash
