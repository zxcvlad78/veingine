#include "client/ui/session_page.hpp"
#include "client/app/util.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::client {
namespace {
bool label(SessionPage &p,Client &c,ecs::EcsEntity parent,int32_t order,float height,const char *text,float font,ui::UiColor color){
    ui::Node n{};n.height=ui::px(height);ecs::EcsEntity e{};
    return menu_tree_node(p.tree,n,parent,order,&e)&&menu_tree_label(p.tree,c,e,text,font,color);
}
bool pair(SessionPage &p,Client &c,ecs::EcsEntity parent,int32_t order,float height,const char *left,MenuIntent a,
          const char *right,MenuIntent b,float font){
    ui::Node row{};row.height=ui::px(height);row.flex_direction=ui::FlexDirection::Row;row.align_items=ui::Align::Stretch;
    row.justify_content=ui::Justify::SpaceBetween;
    ecs::EcsEntity e{};if(!menu_tree_node(p.tree,row,parent,order,&e))return false;
    ui::Node n{};n.width=ui::percent(48);n.height=ui::percent(100);
    auto cell=[&](int32_t order_index,const char *text,MenuIntent intent){
        if(intent.action!=MenuAction::none)return menu_tree_button(p.tree,c,n,e,order_index,text,font,intent);
        ecs::EcsEntity disabled{};
        return menu_tree_node(p.tree,n,e,order_index,&disabled)&&menu_tree_label(p.tree,c,disabled,text,font,color(c.config->colors.ui_muted));
    };
    return cell(0,left,a)&&cell(1,right,b);
}
uint32_t item_count(const SessionPage &p){return p.mods?p.selection.catalog->mod_count:p.selection.catalog->map_count;}
uint32_t &offset(SessionPage &p){return p.mods?p.mod_offset:p.map_offset;}
void reset_seed(SessionPage &p){
    snprintf(p.seed_bytes,sizeof(p.seed_bytes),"%u",p.selection.resolved.seed);
    p.seed_valid=true;
}
bool refresh_status(SessionPage &p,Client &c){
    const auto &style=c.config->session_menu;
    const bool ready=p.seed_valid&&p.status==SESSION_RESOLVE_OK;
    if(p.seed_valid)snprintf(p.status_text,sizeof(p.status_text),"%s  |  %s",p.selection.resolved.map->name,style.result[p.status]);
    else snprintf(p.status_text,sizeof(p.status_text),"%s",style.seed_invalid);
    auto *text=static_cast<ui::Text *>(ecs::ecs_get(p.tree.world,p.status_node,p.tree.ids.text));
    auto *tint=static_cast<ui::TextColor *>(ecs::ecs_get(p.tree.world,p.status_node,p.tree.ids.text_color));
    if(!text||!tint)return false;
    text->length=strlen(p.status_text);
    tint->color=color(ready?c.config->colors.ui_text:c.config->colors.ui_warning);
    p.tree.layout_dirty=true;p.tree.presented=false;return true;
}
bool parse_seed(SessionPage &p){
    if(!p.selection.resolved.map->generation_version)return true;
    uint32_t seed{};p.seed_valid=parse_map_seed(p.seed_bytes,&seed)&&session_set_seed(p.selection.resolved,seed);
    return p.seed_valid;
}
bool page(SessionPage &p,Client &c){
    const auto &style=c.config->session_menu;const auto &colors=c.config->colors;
    if(style.rows!=p.label_capacity)return false;
    const auto n=item_count(p),from=offset(p);
    if(from>=n&&from)return false;
    const uint32_t count=n-from<style.rows?n-from:style.rows;
    // Root/panel + heading + tabs(3) + list + navigation(3) + status + footer(3).
    if(!menu_tree_create(p.tree,c,17+style.rows))return false;
    ecs::EcsEntity panel{};int32_t order=0;
    if(!menu_tree_panel(p.tree,c,float(style.height),&panel)||
       !label(p,c,panel,order++,float(style.title_height),p.mods?style.mods:style.maps,float(c.config->menu.map_font),color(colors.ui_accent))||
       !pair(p,c,panel,order++,float(style.tabs_height),style.maps,{p.mods?MenuAction::map_page:MenuAction::none,0},style.mods,{p.mods?MenuAction::none:MenuAction::mod_page,0},float(style.font)))return false;
    for(uint32_t i=0;i<count;++i){
        const uint32_t index=from+i;auto &text=p.labels[i];
        if(p.mods){
            const auto &mod=p.selection.catalog->mods[index];const auto choice=session_selection_choice(p.selection,index);
            const char *marker=choice==SessionModChoice::explicit_enabled?style.enabled:choice==SessionModChoice::dependency?style.required:style.disabled;
            snprintf(text,sizeof(text),"%s  %s  %u.%u.%u",marker,mod.name,mod.version.major,mod.version.minor,mod.version.patch);
        }else{
            const auto &map=p.selection.catalog->maps[index];
            snprintf(text,sizeof(text),"%s%s%s",index==p.selection.map_index?style.selected:"",index==p.selection.map_index?"  ":"",map.name);
        }
        ui::Node row{};row.height=ui::px(float(style.row_height));
        if(!menu_tree_button(p.tree,c,row,panel,order++,text,float(style.font),
            {p.mods?MenuAction::mod_toggle:MenuAction::map_select,int32_t(index)}))return false;
    }
    if(!count&&!label(p,c,panel,order++,float(style.row_height),style.empty,float(style.font),color(colors.ui_text)))return false;
    const auto action=p.mods?MenuAction::mod_page:MenuAction::map_page;
    if(!pair(p,c,panel,order++,float(style.nav_height),style.previous,{from?action:MenuAction::none,-1},style.next,{n-from>style.rows? action:MenuAction::none,1},float(style.font)))return false;
    if(!p.mods&&p.selection.resolved.map->generation_version){
        ui::Node row{};row.height=ui::px(float(style.row_height));row.flex_direction=ui::FlexDirection::Row;row.align_items=ui::Align::Stretch;
        row.justify_content=ui::Justify::SpaceBetween;
        ecs::EcsEntity line{},caption{};ui::Node cell{};cell.width=ui::percent(48);cell.height=ui::percent(100);
        if(!menu_tree_node(p.tree,row,panel,order++,&line)||!menu_tree_node(p.tree,cell,line,0,&caption)||
           !menu_tree_label(p.tree,c,caption,style.seed_label,float(style.font),color(colors.ui_text))||
           !menu_tree_text_field(p.tree,c,cell,line,1,p.seed_bytes,sizeof(p.seed_bytes),float(style.font),{MenuAction::seed_change},&p.seed_field))return false;
    }
    if(p.seed_valid)snprintf(p.status_text,sizeof(p.status_text),"%s  |  %s",p.selection.resolved.map->name,style.result[p.status]);
    else snprintf(p.status_text,sizeof(p.status_text),"%s",style.seed_invalid);
    ui::Node state{};state.height=ui::px(float(style.status_height));
    if(!(menu_tree_node(p.tree,state,panel,order++,&p.status_node)&&
        menu_tree_label(p.tree,c,p.status_node,p.status_text,float(style.status_font),color(p.seed_valid&&p.status==SESSION_RESOLVE_OK?colors.ui_text:colors.ui_warning))&&
        pair(p,c,panel,order++,float(style.nav_height),style.back,{MenuAction::back,0},style.launch,{MenuAction::start,0},float(style.font))))return false;
    if(p.allow_load&&c.save_directory){
        ui::Node load{};load.height=ui::px(float(style.nav_height));
        if(!menu_tree_button(p.tree,c,load,panel,order++,c.config->saves.load,float(style.font),{MenuAction::save_page,0}))return false;
    }
    return true;
}
}
bool session_page_open(SessionPage &p,Client &c,const SessionCatalog &catalog){
    if(p.selection.catalog||!c.config||!session_selection_open(p.selection,catalog))return false;
    reset_seed(p);p.label_capacity=c.config->session_menu.rows;
    p.labels=static_cast<char (*)[1280]>(calloc(p.label_capacity,sizeof(*p.labels)));
    if(!p.labels){session_page_close(p);return false;}
    return true;
}
bool session_page_show(SessionPage &p,Client &c){
    if(!p.selection.catalog||!p.labels||p.tree.world)return false;
    if(page(p,c)&&menu_tree_layout(p.tree,c)){
        if(!p.seed_field.generation)return true;
        if(SDL_StartTextInput(c.window.handle)){p.text_window=c.window.handle;return true;}
    }
    session_page_hide(p);return false;
}
void session_page_hide(SessionPage &p){
    if(p.text_window)SDL_StopTextInput(p.text_window);
    p.text_window=nullptr;p.seed_field=p.status_node={};menu_tree_destroy(p.tree);
}
void session_page_close(SessionPage &p){session_page_hide(p);session_selection_close(p.selection);free(p.labels);p={};}
MenuIntent session_page_intent(SessionPage &p,Client &c,MenuIntent intent){
    const uint32_t rows=p.label_capacity;
    switch(intent.action){
    case MenuAction::map_select:
        if(intent.index<0)return {MenuAction::error};
        {const auto previous=p.selection.map_index;
        p.status=session_selection_map(p.selection,uint32_t(intent.index));
        if(p.selection.map_index!=previous)reset_seed(p);}
        break;
    case MenuAction::mod_toggle:
        if(intent.index<0)return {MenuAction::error};
        p.status=session_selection_toggle(p.selection,uint32_t(intent.index));break;
    case MenuAction::map_page:case MenuAction::mod_page:{
        const bool mods=intent.action==MenuAction::mod_page;
        if(!intent.index){p.mods=mods;break;}
        if(p.mods!=mods||!rows)return {MenuAction::error};
        auto &from=offset(p);const auto n=item_count(p);
        if(intent.index<0){if(from>=rows)from-=rows;}
        else if(n-from>rows)from+=rows;
        break;
    }
    case MenuAction::seed_change:
        parse_seed(p);return refresh_status(p,c)?MenuIntent{}:MenuIntent{MenuAction::error};
    case MenuAction::start:case MenuAction::save_page:
        if(!parse_seed(p))return refresh_status(p,c)?MenuIntent{}:MenuIntent{MenuAction::error};
        return intent;
    default:return intent;
    }
    session_page_hide(p);return session_page_show(p,c)?MenuIntent{}:MenuIntent{MenuAction::error};
}
}
