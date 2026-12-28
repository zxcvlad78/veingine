#pragma once
#include "client/app/state.hpp"
#include "veingine/ui/tree.hpp"
namespace veingine::examples::veinbash::client {
enum class MenuAction:uint8_t {none,error,quit,back,start,settings,session,apply,cancel,foreground,background,volume,fullscreen,map_select,mod_toggle,map_page,mod_page,seed_change,connect,address_change,port_change,connect_submit,save_page,save_select,save_previous,save_next};
struct MenuIntent {MenuAction action{};int32_t index{};};
struct MenuTree {
    ecs::EcsWorld *world{};
    ui::UiTree *tree{};
    SDL_Window *window{}; // borrowed from the client
    ui::UiComponents ids{};
    ecs::EcsComponent intent{};
    ecs::EcsEntity root{};
    const ClientPalette *palette{}; // borrowed from the pinned client config
    ui::UiInput input{};
    int width{},height{},pixel_width{},pixel_height{};
    bool presented{},layout_dirty{},window_focused{},pointer_inside{},owns_text_input{};
    ui::UiStyle hint_style{};bool has_hints{};
};
bool menu_tree_create(MenuTree &,Client &,uint32_t node_capacity,size_t preedit_bytes=0);
void menu_tree_destroy(MenuTree &);
bool menu_tree_node(MenuTree &,ui::Node,ecs::EcsEntity,int32_t,ecs::EcsEntity *);
bool menu_tree_label(MenuTree &,Client &,ecs::EcsEntity,const char *,float,ui::UiColor);
bool menu_tree_hint(MenuTree &,Client &,ecs::EcsEntity,const char *,float,uint64_t);
bool menu_tree_art(MenuTree &,Client &,ecs::EcsEntity,HudFrame);
bool menu_tree_button(MenuTree &,Client &,ui::Node,ecs::EcsEntity,int32_t,const char *,float,MenuIntent,ecs::EcsEntity *out=nullptr);
bool menu_tree_slider(MenuTree &,Client &,ui::Node,ecs::EcsEntity,int32_t,const ui::Slider &,const ui::SliderStyle &,MenuIntent,ecs::EcsEntity *out);
bool menu_tree_checkbox(MenuTree &,ui::Node,ecs::EcsEntity,int32_t,const ui::Checkbox &,const ui::ChoiceStyle &,MenuIntent,ecs::EcsEntity *out);
bool menu_tree_text_field(MenuTree &,Client &,ui::Node,ecs::EcsEntity,int32_t,char *,size_t,float,MenuIntent,ecs::EcsEntity *out);
bool menu_tree_panel(MenuTree &,Client &,float height,ecs::EcsEntity *out);
bool menu_tree_layout(MenuTree &,Client &);
bool menu_tree_render(MenuTree &,Client &);
MenuIntent menu_tree_event(MenuTree &,const SDL_Event &);
}
