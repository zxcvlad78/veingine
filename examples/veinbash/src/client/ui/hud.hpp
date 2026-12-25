#pragma once
#include "content/client_config.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ecs/types.hpp"
namespace veingine::examples::veinbash {
inline constexpr uint32_t hud_vertex_budget=65536; // bounded UI draw storage
inline constexpr uint32_t hud_ring_samples=32;
struct HudLayout {
    ui::UiRect top,top_title,top_clock,top_resources,top_population,map_frame,map,details_frame,portrait,portrait_health,details,commands_frame,command_cells[HUD_ACTION_COUNT],global_build,commands_heading,inventory_frame,inventory_heading,inventory,status,roster,group_cells[max_control_groups];
    uint32_t group_count;
    uint32_t command_label_min_px;
};
HudLayout hud_layout(float width,float height,const ClientConfig &);
struct HudResourcePage {ui::UiRect cells,previous,next;uint32_t offset,count,total;float stride;};
enum class HudMaterialKind : uint8_t {none, build, site, recipe, recruitment};
struct HudMaterialKey {HudMaterialKind kind{};uint32_t definition{};ecs::EcsEntity stock{};};
constexpr uint32_t choice_rows=5;
struct HudChoiceHit {ui::UiRect rect{};uint32_t id{UINT32_MAX};};
// Pure derived click targets of the last successfully presented HUD frame.
// IDs do not change when availability changes between drawing and an event.
struct HudInputSnapshot {
    HudLayout layout{};ui::UiRect popup{};HudChoiceHit choices[choice_rows]{};
    HudAction mode{HUD_ACTION_COUNT};uint32_t choice_total{},choice_count{};
    HudMaterialKey material_key{};HudResourcePage materials{};
    bool valid{};
};
HudAction hud_presented_action(const HudInputSnapshot &,float x,float y);
uint32_t hud_presented_choice(const HudInputSnapshot &,HudAction active,float x,float y);
// One geometry contract for visible top resource rows and page controls.
HudResourcePage hud_resource_page(const HudLayout &,uint32_t total,uint32_t offset);
HudResourcePage hud_paged_row(ui::UiRect,float minimum,uint32_t total,uint32_t offset);
uint32_t hud_resource_page_step(const HudResourcePage &,bool forward);
ui::UiRect hud_map_fit(ui::UiRect,float world_width,float world_depth);
struct InventoryTotals;
// Selected-unit details are independent of optional inventory capability.
// Keep the actual stock quantity visible even for a long authored name.
bool hud_headquarters_stock_text(char *,size_t,const char *name,const char *quantity);
void hud_actor_motion_text(char *,size_t,float speed);
void hud_actor_phase_text(char *,size_t,const char *phase,const char *subject);
// Font metric-aware single-line label: vertical centering, bounded shrinking,
// UTF-8 scalar-safe ellipsis rather than clipping half a glyph.
bool hud_label(ui::UiContext *,const ui::UiFont &,ui::UiRect,const char *,ui::UiColor,float scale);
// Shared small top hotkey + authored label overlay. The cell is also the hit region.
bool hud_command_badges(ui::UiContext *,const ui::UiFont &,const HudLayout &,ui::UiRect,const HudActionMeta &,ui::UiColor ink,ui::UiColor accent);
bool hud_health(ui::UiContext *,const ui::UiFont &,ui::UiRect,float hp,float max_hp,ui::UiColor panel,ui::UiColor fill,ui::UiColor ink);
// Passive, width-bounded word-wrapped help positioned around the actual hover.
ui::UiRect hud_help_anchor(const HudLayout &,ui::UiRect);
bool hud_context_help(ui::UiContext *,const ui::UiFont &,const ClientConfig &,ui::UiRect viewport,ui::UiRect anchor,const char *title,const char *message);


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
ui::Frame hud_frame_style(ui::UiTexture,const HudArt &,float border);
void hud_frame(ui::UiContext *,ui::UiTexture,const HudArt &,ui::UiRect);
void hud_lower_frame(ui::UiContext *,ui::UiTexture,const HudArt &,const HudLayout &,float width);
void hud_divider(ui::UiContext *,ui::UiTexture,const HudArt &,float x,float y,float height);
}
