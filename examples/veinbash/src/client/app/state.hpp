#pragma once
#include "client/assets/assets.hpp"
#include "client/app/settings.hpp"
#include "client/ui/minimap_data.hpp"
#include "client/ui/hud.hpp"
#include "client/render/portrait.hpp"
#include "client/render/weather_fx.hpp"
#include "client/render/selection_rings.hpp"
#include "client/render/ground_view.hpp"
#include "presentation/selection.hpp"
#include "client/diagnostics/profile.hpp"
#include "simulation/match/match.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include "veingine/scene/hierarchy.hpp"

namespace veingine::examples::veinbash {
struct Actors;struct Fog;struct Logistics;struct Construction;struct Combat;struct Orders;struct Recruitment;struct ClientAudio;struct ClientImpactFx;struct ClientStainOverlay;
}
namespace veingine::examples::veinbash::client {
namespace r3=renderer3d;
namespace gfx=graphics;
namespace pl=platform;
namespace ug=ui_gl;
// Private application composition state; subsystems remain independent ECS
// owners. Diagnostics have their own state, not gameplay authority.
struct SmokeState {
    ecs::EcsEntity first_actor{};
    float start_x{},start_z{};
    bool commanded{},skin_animated{};
    uint64_t min_draw_interval_ns{UINT64_MAX},audio_contacts{},audio_footfalls{};
    uint32_t paced_draws{};
    const char *work_capture_prefix{},*resource_capture{},*selection_capture{},*combat_capture{};
    uint64_t captured_work_clips{};
};
struct ConsoleOverlay;struct InventoryPopup;
struct Client {
    ConsoleOverlay *console{};
    InventoryPopup *inventory_popup{};
    MatchRuntime *match{};
    UserSettings settings{};
    char *settings_path{},*save_directory{};int save_dir_fd{-1};
    uint64_t authority_fingerprint{};
    bool save_load_rejected{};
    bool settings_warning{};
    ClientAssets assets{};
    ClientPortrait portrait{};
    ClientAudio *audio{};
    ClientImpactFx *impact_fx{};ClientStainOverlay *stain_overlay{};
    ClientWeatherFx weather_fx{};
    SelectionRings rings{};
    const EnvironmentConfig *environment_config{};
    const Content *content{};
    const ClientConfig *config{};
    const MatchConfig *match_config{};
    uint32_t local_player{};
    gfx::Texture fog_texture{},minimap_marks{};
    uint8_t *fog_pixels{},*map_marks{},*map_marks_previous{};
    uint64_t fog_uploaded{};
    MinimapMarkerCache minimap_cache{};
    r3::Bounds3D *deposit_bounds{};uint8_t *deposit_bounds_valid{},*deposit_seen{};bool deposit_bounds_ready{};
    PresentationWorld present{};
    GroundPresentation ground_view{};
    r3::RenderComponents render_ids{};
    ecs::EcsComponent lod_id{};
    r3::LodStats lod_stats{};
    ActorVisualComponents actor_visual_ids{};
    r3::RenderScratch *render{};
    r3::ShadowPass *shadow{};
    r3::PostPass *post{};
    gfx::RenderTarget hdr{};
    ClientProfile profile{};
    r3::LitProgram lit{};
    ecs::EcsEntity camera{}, light{};
    Selection selection{};
    ecs::EcsEntity *pending_sites{},*new_actors{},*command_members{};
    uint8_t *gather_tools{};bool gather_no_tool{};
    ResourceAmount *hud_stock_rows{};uint32_t resource_offset{},material_offset{};
    // Published inventory row identities from the last HUD presentation.
    ecs::EcsEntity hud_stock_entity{};uint32_t hud_stock_offset{},hud_stock_count{};
    ecs::EcsEntity selected_building{},delivery_target{},haul_source{};
    uint32_t selected_deposit{UINT32_MAX};
    uint32_t selection_offset{},pending_count{},build_definition{UINT32_MAX},recipe_choice{UINT32_MAX},haul_resource{UINT32_MAX},recruitment_choice{UINT32_MAX},equipment_choice{UINT32_MAX},rendered_actors{},inventory_offset{};
    pl::Window window{};
    gfx::RenderError error{};
    pl::WindowError window_error{};
    ui::UiFontAtlas font{};
    gfx::Texture font_texture{};
    ui::UiContext *hud{};
    HudInputSnapshot hud_input{};
    ug::UiGlRenderer hud_gl{};
    CursorRole cursor_role{CURSOR_DEFAULT};
    HudAction command_mode{HUD_ACTION_COUNT},choice_mode{HUD_ACTION_COUNT};
    uint32_t choice_offset{};
    SDL_Scancode snap_toggle_key{};bool snap_enabled{true};
    SDL_Scancode keys[INPUT_CONTROL_COUNT]{},action_keys[HUD_ACTION_COUNT]{},group_keys[max_control_groups]{};
    uint32_t last_group{UINT32_MAX};uint64_t last_group_ns{};
    bool minimap_drag{},target_hostile{};
    r3::View3D view{};
    r3::Matrix4 vp{};
    float cx{}, cz{}, height{}, mx{-1}, my{-1}, press_x{}, press_y{}, target_x{}, target_z{};
    float target_age{};
    int w{}, h{}, pw{}, ph{};
    bool running{true}, smoke{}, visible_smoke{}, failed{}, dragging{}, view_valid{}, target_valid{};
    uint64_t last_draw_ns{};
    double visual_seconds{};
    SmokeState diagnostics{};
    char status[320]{}; // full reflected display name plus activity text
};
} // namespace veingine::examples::veinbash::client
