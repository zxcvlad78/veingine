#pragma once
#include "client/app/state.hpp"
#include "veingine/ui/tree.hpp"
namespace veingine::examples::veinbash::client {
enum class MenuAction:uint8_t {none,error,quit,back,start,settings,session,apply,cancel,foreground_step,background_step,volume_step,fullscreen,map_select,mod_toggle,map_page,mod_page};
struct MenuIntent {MenuAction action{};int32_t index{};};
struct MenuTree {
    ecs::EcsWorld *world{};
    ui::UiTree *tree{};
    ui::UiComponents ids{};
    ecs::EcsComponent intent{};
    ecs::EcsEntity root{};
    ui::UiInput input{};
    int width{},height{},pixel_width{},pixel_height{};
    bool presented{};
};
bool menu_tree_create(MenuTree &,Client &,uint32_t node_capacity);
void menu_tree_destroy(MenuTree &);
bool menu_tree_node(MenuTree &,ui::Node,ecs::EcsEntity,int32_t,ecs::EcsEntity *);
bool menu_tree_label(MenuTree &,Client &,ecs::EcsEntity,const char *,float,ui::UiColor);
bool menu_tree_art(MenuTree &,Client &,ecs::EcsEntity,HudFrame);
bool menu_tree_button(MenuTree &,Client &,ui::Node,ecs::EcsEntity,int32_t,const char *,float,MenuIntent,ecs::EcsEntity *out=nullptr);
bool menu_tree_panel(MenuTree &,Client &,float height,ecs::EcsEntity *out);
bool menu_tree_layout(MenuTree &,Client &);
bool menu_tree_render(MenuTree &,Client &);
MenuIntent menu_tree_event(MenuTree &,const SDL_Event &);
}
