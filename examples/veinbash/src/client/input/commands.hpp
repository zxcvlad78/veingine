#pragma once
#include "client/app/state.hpp"
#include "client/ui/hud.hpp"
#include "simulation/orders.hpp"

namespace veingine::examples::veinbash::client {
struct ActorCommandFacts {
    bool owned{},move{},attack{},carry{},gather{},retry{};
    uint32_t gather_tool{inventory_no_tool};
};
struct CommandCapabilities {
    HudActionMask mask{},blocked{}; // present capabilities may be temporarily unavailable
    LogisticsStatus recipe_status{LOGISTICS_INVALID};bool recipe_busy{};
    uint32_t eligible[HUD_ACTION_COUNT]{};
    uint32_t gather_tool{inventory_no_tool};
};
enum class OrderMode { context,move,haul,attack,gather,construct };
OrderMode action_target_mode(HudAction);
CursorRole preview_order_cursor(Client &,float x,float y,uint32_t hovered_deposit,double deposit_depth,bool control);
bool action_has_choices(HudAction);
enum class ChoiceIcon : uint8_t { none,resource,actor,building };
struct ChoiceDisplay {const char *name{};ChoiceIcon icon{};uint32_t index{};};
ChoiceDisplay choice_display(const Client &,HudAction,uint32_t index);
void cycle_resource(Client &);
void cycle_recipe(Client &);
ActorCommandFacts actor_command_facts(Client &,ecs::EcsEntity);
bool eligible_order(Client &,ecs::EcsEntity actor,OrderKind,uint32_t required_tool);
bool issue_world_order(Client &,float gx,float gz,ecs::EcsEntity to_storage={},uint32_t picked=UINT32_MAX,bool screen_pick=false,bool append=false);
bool issue_move(Client &,float x,float y,OrderMode mode=OrderMode::context,bool append=false);
CommandCapabilities command_capabilities(Client &);
bool action_enabled(Client &,HudAction);
bool equipment_resource(const Client &,uint32_t resource);
HudLayout command_layout(Client &,const CommandCapabilities &);
HudLayout command_layout(Client &);
const char *action_name(const Client &,HudAction);
const char *action_help(const Client &,HudAction);
const char *recipe_status_text(LogisticsStatus,bool busy=false);
const char *action_key(const Client &,HudAction);
uint32_t choice_total(Client &);
uint32_t choice_index(Client &,uint32_t ordinal);
ui::UiRect choice_panel(const Client &,const HudLayout &);
ui::UiRect choice_cell(ui::UiRect,uint32_t);
HudInputSnapshot prepare_hud_input(Client &,const HudLayout &);
bool choice_click(Client &,float x,float y);
bool open_choices(Client &,HudAction);
bool invoke_action(Client &,HudAction);
HudAction key_action(const Client &,SDL_Scancode);
} // namespace veingine::examples::veinbash::client
