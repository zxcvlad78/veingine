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
bool page(SessionPage &p,Client &c){
    const auto &style=c.config->session_menu;const auto &colors=c.config->colors;
    if(style.rows!=p.label_capacity)return false;
    const auto n=item_count(p),from=offset(p);
    if(from>=n&&from)return false;
    const uint32_t count=n-from<style.rows?n-from:style.rows;
    // Root/panel + heading + tabs(3) + list + navigation(3) + status + footer(3).
    if(!menu_tree_create(p.tree,c,13+style.rows))return false;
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
    snprintf(p.status_text,sizeof(p.status_text),"%s  |  %s",p.selection.resolved.map->name,style.result[p.status]);
    return label(p,c,panel,order++,float(style.status_height),p.status_text,float(style.status_font),
        color(p.status==SESSION_RESOLVE_OK?colors.ui_text:colors.ui_warning))&&
        pair(p,c,panel,order++,float(style.nav_height),style.back,{MenuAction::back,0},style.launch,{MenuAction::start,0},float(style.font));
}
}
bool session_page_open(SessionPage &p,Client &c,const SessionCatalog &catalog){
    if(p.selection.catalog||!c.config||!session_selection_open(p.selection,catalog))return false;
    p.label_capacity=c.config->session_menu.rows;
    p.labels=static_cast<char (*)[1280]>(calloc(p.label_capacity,sizeof(*p.labels)));
    if(!p.labels){session_page_close(p);return false;}
    return true;
}
bool session_page_show(SessionPage &p,Client &c){
    if(!p.selection.catalog||!p.labels||p.tree.world)return false;
    if(page(p,c)&&menu_tree_layout(p.tree,c))return true;
    session_page_hide(p);return false;
}
void session_page_hide(SessionPage &p){menu_tree_destroy(p.tree);}
void session_page_close(SessionPage &p){session_page_hide(p);session_selection_close(p.selection);free(p.labels);p={};}
MenuIntent session_page_intent(SessionPage &p,Client &c,MenuIntent intent){
    const uint32_t rows=p.label_capacity;
    switch(intent.action){
    case MenuAction::map_select:
        if(intent.index<0)return {MenuAction::error};
        p.status=session_selection_map(p.selection,uint32_t(intent.index));break;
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
    default:return intent;
    }
    session_page_hide(p);return session_page_show(p,c)?MenuIntent{}:MenuIntent{MenuAction::error};
}
}
