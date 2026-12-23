#pragma once
#include "content/client_config.hpp"
#include "veingine/ui/types.hpp"
#include "veingine/ui/font.hpp"
namespace veingine::examples::veinbash {
struct HudLayout {
    ui::UiRect top,top_title,top_resources,top_population,map_frame,map,details_frame,portrait,details,commands_frame,command_cells[HUD_ACTION_COUNT],global_build,commands_heading,inventory_frame,inventory_heading,inventory,status,roster,group_cells[max_control_groups];
    uint32_t group_count;
};
HudLayout hud_layout(float width,float height,const ClientConfig &);
struct HudResourcePage {ui::UiRect cells,previous,next;uint32_t offset,count,total;float stride;};
// One geometry contract for visible top resource rows and page controls.
HudResourcePage hud_resource_page(const HudLayout &,uint32_t total,uint32_t offset);
uint32_t hud_resource_page_step(const HudResourcePage &,bool forward);
ui::UiRect hud_map_fit(ui::UiRect,float world_width,float world_depth);
// Font metric-aware single-line label: vertical centering, bounded shrinking,
// UTF-8 scalar-safe ellipsis rather than clipping half a glyph.
bool hud_label(ui::UiContext *,const ui::UiFont &,ui::UiRect,const char *,ui::UiColor,float scale);
using HudActionMask=uint32_t;
static_assert(HUD_ACTION_COUNT<32);
constexpr HudActionMask hud_action_bit(HudAction action){return action<HUD_ACTION_COUNT?HudActionMask(1)<<action:0;}
// Pack only contextual actions into physical slots. Build is a separate
// player-level top-bar control, never a unit/building command cell.
void hud_commands(HudLayout *,const ClientConfig &,HudActionMask,bool global_build);
bool hud_contains(ui::UiRect,float x,float y);
// Field-overlay culling with floating-point margin (header can be smaller than margin).
bool hud_world_marker_visible(float x,float y,float width,float height,uint32_t header,uint32_t bottom,float margin);
uint32_t hud_roster_columns(const HudLayout &);
uint32_t hud_roster_capacity(const HudLayout &);
ui::UiRect hud_roster_cell(const HudLayout &,uint32_t index);
uint32_t hud_group_hit(const HudLayout &,float x,float y);
HudAction hud_hit(const HudLayout &,float x,float y);
uint32_t hud_icon(const HudIcon *,uint32_t count,const char *key,uint32_t fallback);
ui::UiRect hud_tile_uv(const HudArt &,uint32_t tile);
void hud_sprite(ui::UiContext *,ui::UiTexture,const HudArt &,uint32_t tile,ui::UiRect,ui::UiColor tint);
void hud_frame(ui::UiContext *,ui::UiTexture,const HudArt &,ui::UiRect);
void hud_divider(ui::UiContext *,ui::UiTexture,const HudArt &,float x,float y,float height);
}
