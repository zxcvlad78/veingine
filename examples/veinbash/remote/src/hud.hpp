#pragma once
#include "client/ui/hud.hpp"
#include "client/ui/hud_canvas.hpp"
#include "client/ui/minimap_data.hpp"
#include "veingine/ui/tree.hpp"
#include "remote_service.hpp"
#include "placement_input.hpp"
#include "haul_input.hpp"
#include "production_input.hpp"
namespace veingine::examples::veinbash::remote {
struct View;
struct HudState {
    ui::UiFontAtlas font{};graphics::Texture font_texture{},marks{};
    ui::UiContext *canvas{};ui_gl::UiGlRenderer gl{};
    ecs::EcsWorld *world{};ui::UiTree *tree{};ui::UiComponents ids{};
    ecs::EcsEntity root{},actions[HUD_ACTION_COUNT]{};
    ui::UiInput input{};HudLayout layout{};
    MinimapMarkerCache marker_cache{};uint8_t *marker_pixels{},*marker_previous{};size_t marker_bytes{};
    uint64_t marker_ordinal{},presented_selection{};
    HudActionMask mask{};int w{},h{};bool presented{},global_build{},captured{};
};
struct HudModel {
    uint64_t selection{},deposit{};
    const PlacementInput *placement{};const HaulInput *haul{};const ProductionInput *production{};
    HudAction mode{HUD_ACTION_COUNT};
    const char *status{};
};
HudActionMask hud_capabilities(const server::Projection &,const EconomyContent &,const HudModel &,bool *global_build);
bool hud_open(HudState *,ClientAssets &,graphics::RenderError *);
void hud_close(HudState *);
bool hud_draw(HudState &,View &,const server::RemoteService *,const HudModel &);
// Process only the last actually presented retained tree. HUD gestures never
// fall through to world commands; clicked action is revalidated by caller.
bool hud_pointer(HudState &,const SDL_Event &,uint64_t selection,HudAction *,bool *consumed);
}
