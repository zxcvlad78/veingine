#include "client/ui/settings_page.hpp"
#include "client/app/runtime.hpp"
#include "client/app/util.hpp"
namespace veingine::examples::veinbash::client {
namespace {
ui::Slider *slider(MenuTree &m,ecs::EcsEntity e){return static_cast<ui::Slider *>(ecs::ecs_get(m.world,e,m.ids.slider));}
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
    auto *foreground=slider(m,p.sliders[0]);auto *background=slider(m,p.sliders[1]);auto *volume=slider(m,p.sliders[2]);
    auto *fullscreen=static_cast<ui::Checkbox *>(ecs::ecs_get(m.world,p.fullscreen,m.ids.checkbox));
    if(!message||!foreground||!background||!volume||!fullscreen)return false;
    fullscreen->checked=p.draft.fullscreen;
    foreground->value=float(p.draft.foreground);
    background->maximum=float(p.draft.foreground);background->value=float(p.draft.background);
    volume->value=float(p.draft.master_percent);
    message->length=strlen(p.message);m.layout_dirty=true;m.presented=false;
    return true;
}
}
bool settings_page_create(SettingsPage &p,MenuTree &m,Client &c){
    p={};p.draft=c.settings;
    const auto &style=c.config->menu;const auto &colors=c.config->colors;
    // Derive the admissible range from the authoritative simulation clock and
    // selected view's catch-up limit. A tighter background cap constrains the
    // corresponding slider, not an independent gameplay constant.
    p.minimum_background=1;
    while(p.minimum_background<=maximum_foreground_fps&&
          !client_pacing_valid(maximum_foreground_fps,p.minimum_background,c.config->max_catchup,c.match_config->step_ns))
        ++p.minimum_background;
    if(p.minimum_background>maximum_foreground_fps)return false;
    p.minimum_foreground=p.minimum_background>minimum_foreground_fps?p.minimum_background:minimum_foreground_fps;
    if(!settings_valid(p.draft,c.config->max_catchup,c.match_config->step_ns))return false;
    if(c.settings_warning)snprintf(p.message,sizeof(p.message),"Saved settings unavailable; defaults active");
    // Root, panel, heading, four rows each with label/value/control, status,
    // footer and two buttons. Sliders add their required input via ECS.
    if(!menu_tree_create(m,c,23))return false;
    ecs::EcsEntity panel{},heading{};
    if(!menu_tree_panel(m,c,float(style.settings_height),&panel))return false;
    ui::Node title{};title.height=ui::px(float(style.title_height));
    if(!menu_tree_node(m,title,panel,0,&heading)||!menu_tree_label(m,c,heading,style.settings_title,float(style.title_font),color(colors.ui_accent)))return false;
    const char *labels[]{style.foreground_label,style.background_label,style.volume_label,style.fullscreen_label};
    const auto &help=style.settings_help;
    const char *hints[]{help.foreground,help.background,help.volume,help.fullscreen};
    const MenuAction actions[]{MenuAction::foreground,MenuAction::background,MenuAction::volume,MenuAction::fullscreen};
    const ui::Slider ranges[]{
        {float(p.minimum_foreground),float(maximum_foreground_fps),float(p.draft.foreground),float(style.settings_step)},
        {float(p.minimum_background),float(p.draft.foreground),float(p.draft.background),float(style.settings_step)},
        {0,100,float(p.draft.master_percent),float(style.volume_step)}};
    // Reuse the authored UI palette and row-size scale of the menu.
    const auto panel_color=color(colors.ui_panel),accent=color(colors.ui_accent),text=color(colors.ui_text),muted=color(colors.ui_muted);
    if(help.present){
        m.has_hints=true;
        m.hint_style={panel_color,panel_color,muted,accent,accent,text,accent,float(help.padding),float(help.border),float(help.spacing)};
    }
    const float row_size=float(style.settings_row_height);
    const ui::SliderStyle skin{panel_color,accent,text,muted,muted,panel_color,muted,muted,muted,accent,row_size*.25f,row_size*.33f,1.f};
    const ui::ChoiceStyle toggle_skin{panel_color,muted,muted,panel_color,accent,muted,muted,accent,row_size*.70f,1.f};
    ui::Node row{};row.height=ui::px(row_size);row.flex_direction=ui::FlexDirection::Row;row.align_items=ui::Align::Stretch;
    row.column_gap=ui::px(float(style.gap));
    ui::Node key{};key.width=ui::percent(43);
    ui::Node value{};value.width=ui::percent(18);
    ui::Node control{};control.flex_grow=1;
    for(int i=0;i<4;++i){
        ecs::EcsEntity r{},k{};
        if(!menu_tree_node(m,row,panel,i+1,&r)||!menu_tree_node(m,key,r,0,&k)||
           !menu_tree_label(m,c,k,labels[i],float(style.settings_font),color(colors.ui_text))||
           !menu_tree_node(m,value,r,2,&p.value_nodes[i])||!menu_tree_label(m,c,p.value_nodes[i],p.values[i],float(style.settings_font),accent))return false;
        if(i<3){
            ui::Node slider_node=control;
            slider_node.padding=ui::all(ui::px(row_size*.15f));
            if(!menu_tree_slider(m,c,slider_node,r,3,ranges[i],skin,{actions[i]},&p.sliders[i]))return false;
        }else if(!menu_tree_checkbox(m,control,r,3,{p.draft.fullscreen},toggle_skin,{actions[i],1},&p.fullscreen))return false;
        if(help.present){
            const auto e=i<3?p.sliders[i]:p.fullscreen;
            const uint64_t delay=uint64_t(help.delay_ms)*1000000; // milliseconds to nanoseconds
            if(!menu_tree_hint(m,c,k,hints[i],float(help.font),delay)||
               !menu_tree_hint(m,c,e,hints[i],float(help.font),delay))return false;
        }
    }
    ui::Node status_node{};status_node.height=ui::px(row_size);
    ecs::EcsEntity footer{};
    if(!menu_tree_node(m,status_node,panel,5,&p.message_node)||
       !menu_tree_label(m,c,p.message_node,p.message,float(style.settings_font),color(colors.ui_warning))||
       !menu_tree_node(m,row,panel,6,&footer))return false;
    ui::Node b{};b.flex_grow=1;
    return menu_tree_button(m,c,b,footer,0,style.apply_label,float(style.settings_font),{MenuAction::apply})&&
           menu_tree_button(m,c,b,footer,1,style.cancel_label,float(style.settings_font),{MenuAction::cancel})&&refresh(p,m);
}
SettingsAction settings_page_action(SettingsPage &p,MenuTree &m,Client &c,MenuIntent intent){
    if(intent.action==MenuAction::cancel||intent.action==MenuAction::back)return SettingsAction::back;
    if(intent.action==MenuAction::apply){
        const char *why{};
        if(apply_settings(c,p.draft,&why))return SettingsAction::back;
        snprintf(p.message,sizeof(p.message),"%s",why?why:"Settings failed");
        return refresh(p,m)?SettingsAction::stay:SettingsAction::error;
    }
    if(intent.action==MenuAction::fullscreen&&intent.index==1){
        const auto *toggle=static_cast<const ui::Checkbox *>(ecs::ecs_get_const(m.world,p.fullscreen,m.ids.checkbox));
        if(!toggle||!toggle->changed)return SettingsAction::error;
        p.draft.fullscreen=toggle->checked;
    }
    else{
        uint32_t i;
        switch(intent.action){
        case MenuAction::foreground:i=0;break;
        case MenuAction::background:i=1;break;
        case MenuAction::volume:i=2;break;
        default:return SettingsAction::stay;
        }
        const auto *s=slider(m,p.sliders[i]);
        // Integral authored ranges/lattice; all interaction arithmetic belongs
        // to the generic slider. Reject inconsistent events instead of casting.
        if(!s||!s->changed||!(s->value>=s->minimum&&s->value<=s->maximum&&s->value>=0&&s->value<=100))return SettingsAction::error;
        const uint32_t v=uint32_t(s->value);if(float(v)!=s->value)return SettingsAction::error;
        if(i==0){p.draft.foreground=v;if(p.draft.background>v)p.draft.background=v;}
        else if(i==1)p.draft.background=v;
        else p.draft.master_percent=v;
    }
    if(!settings_valid(p.draft,c.config->max_catchup,c.match_config->step_ns))return SettingsAction::error;
    *p.message=0;
    return refresh(p,m)?SettingsAction::stay:SettingsAction::error;
}
}
