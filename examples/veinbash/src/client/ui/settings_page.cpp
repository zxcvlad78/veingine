#include "client/ui/settings_page.hpp"
#include "client/app/runtime.hpp"
#include "client/app/util.hpp"
namespace veingine::examples::veinbash::client {
namespace {
bool refresh(SettingsPage &p,MenuTree &m){
    snprintf(p.values[0],sizeof(p.values[0]),"%u FPS",p.draft.foreground);
    snprintf(p.values[1],sizeof(p.values[1]),"%u FPS",p.draft.background);
    snprintf(p.values[2],sizeof(p.values[2]),"%u%%",p.draft.master_percent);
    snprintf(p.values[3],sizeof(p.values[3]),"%s",p.draft.fullscreen?"On":"Off");
    for(unsigned i=0;i<4;++i){
        auto *text=static_cast<ui::Text *>(ecs::ecs_get(m.world,p.value_nodes[i],m.ids.text));
        if(!text)return false;
        text->length=strlen(p.values[i]);
    }
    auto *message=static_cast<ui::Text *>(ecs::ecs_get(m.world,p.message_node,m.ids.text));
    if(!message)return false;
    message->length=strlen(p.message);m.width=m.height=0;m.presented=false; // text changed: relayout before hit testing
    return true;
}
uint32_t adjust(uint32_t old,int32_t direction,uint32_t step,uint32_t lo,uint32_t hi){
    const int64_t value=int64_t(old)+int64_t(direction)*step;
    return value<int64_t(lo)?lo:value>int64_t(hi)?hi:uint32_t(value);
}
}
bool settings_page_create(SettingsPage &p,MenuTree &m,Client &c){
    p={};p.draft=c.settings;
    const auto &style=c.config->menu;
    if(c.settings_warning)snprintf(p.message,sizeof(p.message),"Saved settings unavailable; defaults active");
    // Root, panel, heading, four rows each with label/value/two controls
    // (fullscreen uses a single toggle), status row, two footer controls.
    if(!menu_tree_create(m,c,28))return false;
    ecs::EcsEntity panel{},heading{};
    if(!menu_tree_panel(m,c,float(style.settings_height),&panel))return false;
    ui::Node title{};title.height=ui::px(float(style.title_height));
    if(!menu_tree_node(m,title,panel,0,&heading)||!menu_tree_label(m,c,heading,style.settings_title,float(style.title_font),color(c.config->colors.ui_accent)))return false;
    const char *labels[]{style.foreground_label,style.background_label,style.volume_label,style.fullscreen_label};
    const MenuAction actions[]{MenuAction::foreground_step,MenuAction::background_step,MenuAction::volume_step,MenuAction::fullscreen};
    ui::Node row{};row.height=ui::px(float(style.settings_row_height));row.flex_direction=ui::FlexDirection::Row;row.align_items=ui::Align::Stretch;
    ui::Node key{};key.width=ui::percent(44);
    ui::Node value{};value.flex_grow=1;
    ui::Node control{};control.width=ui::percent(14);
    for(int i=0;i<4;++i){
        ecs::EcsEntity r{},k{};
        if(!menu_tree_node(m,row,panel,i+1,&r)||!menu_tree_node(m,key,r,0,&k)||
           !menu_tree_label(m,c,k,labels[i],float(style.settings_font),color(c.config->colors.ui_text)))return false;
        if(i<3&&!menu_tree_button(m,c,control,r,1,"-",float(style.settings_font),{actions[i],-1}))return false;
        if(!menu_tree_node(m,value,r,2,&p.value_nodes[i])||!menu_tree_label(m,c,p.value_nodes[i],p.values[i],float(style.settings_font),color(c.config->colors.ui_accent)))return false;
        if(!menu_tree_button(m,c,control,r,3,i==3?"Toggle":"+",float(style.settings_font),{actions[i],1}))return false;
    }
    ui::Node status_node{};status_node.height=ui::px(float(style.settings_row_height));
    ecs::EcsEntity footer{};
    if(!menu_tree_node(m,status_node,panel,5,&p.message_node)||
       !menu_tree_label(m,c,p.message_node,p.message,float(style.settings_font),color(c.config->colors.ui_warning))||
       !menu_tree_node(m,row,panel,6,&footer))return false;
    ui::Node b{};b.flex_grow=1;
    return menu_tree_button(m,c,b,footer,0,style.apply_label,float(style.settings_font),{MenuAction::apply})&&
           menu_tree_button(m,c,b,footer,1,style.cancel_label,float(style.settings_font),{MenuAction::cancel})&&refresh(p,m);
}
SettingsAction settings_page_action(SettingsPage &p,MenuTree &m,Client &c,MenuIntent intent){
    const auto &style=c.config->menu;
    if(intent.action==MenuAction::cancel||intent.action==MenuAction::back)return SettingsAction::back;
    if(intent.action==MenuAction::apply){
        const char *why{};
        if(apply_settings(c,p.draft,&why))return SettingsAction::back;
        snprintf(p.message,sizeof(p.message),"%s",why?why:"Settings failed");
        return refresh(p,m)?SettingsAction::stay:SettingsAction::error;
    }
    if(intent.index!=1&&intent.index!=-1)return SettingsAction::stay;
    // The selected authoritative match defines the minimum background cap.
    // Keep the draft valid as the user adjusts each control; Apply revalidates.
    uint32_t minimum_background=1;
    while(minimum_background<=maximum_foreground_fps&&
          !client_pacing_valid(maximum_foreground_fps,minimum_background,c.config->max_catchup,c.match_config->step_ns))
        ++minimum_background;
    if(minimum_background>maximum_foreground_fps)return SettingsAction::error;
    const uint32_t minimum_foreground=minimum_background>minimum_foreground_fps?minimum_background:minimum_foreground_fps;
    switch(intent.action){
    case MenuAction::foreground_step:
        p.draft.foreground=adjust(p.draft.foreground,intent.index,style.settings_step,minimum_foreground,maximum_foreground_fps);
        if(p.draft.background>p.draft.foreground)p.draft.background=p.draft.foreground;
        break;
    case MenuAction::background_step:p.draft.background=adjust(p.draft.background,intent.index,style.settings_step,minimum_background,p.draft.foreground);break;
    case MenuAction::volume_step:p.draft.master_percent=adjust(p.draft.master_percent,intent.index,style.volume_step,0,100);break;
    case MenuAction::fullscreen:p.draft.fullscreen=!p.draft.fullscreen;break;
    default:return SettingsAction::stay;
    }
    *p.message=0;
    return refresh(p,m)?SettingsAction::stay:SettingsAction::error;
}
}
