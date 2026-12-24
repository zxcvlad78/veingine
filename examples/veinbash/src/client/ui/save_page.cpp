#include "client/ui/save_page.hpp"
#include "client/app/util.hpp"
#include <stdlib.h>
namespace veingine::examples::veinbash::client {
namespace {
bool build(SavePage &p,Client &c){
    const auto &s=c.config->session_menu;const auto &v=c.config->saves;
    const auto ink=color(c.config->colors.ui_text),accent=color(c.config->colors.ui_accent),warning=color(c.config->colors.ui_warning);
    ecs::EcsEntity panel{},e{};int32_t order=0;
    if(!menu_tree_create(p.tree,c,10+s.rows)||!menu_tree_panel(p.tree,c,float(s.height),&panel))return false;
    auto label=[&](const char *text,float height,float font,ui::UiColor tint){
        ui::Node node{};node.height=ui::px(height);return menu_tree_node(p.tree,node,panel,order++,&e)&&menu_tree_label(p.tree,c,e,text,font,tint);
    };
    if(!label(v.title,float(s.title_height),float(c.config->menu.map_font),accent)||
       !label(p.error?v.failed:v.help,float(s.status_height),float(s.status_font),p.error?warning:ink))return false;
    if(!p.count&&!label(v.empty,float(s.row_height),float(s.font),ink))return false;
    ui::Node row{};row.height=ui::px(float(s.row_height));
    const uint32_t end=p.count-p.offset<s.rows?p.count:p.offset+s.rows;
    for(uint32_t i=p.offset;i<end;++i)
        if(!menu_tree_button(p.tree,c,row,panel,order++,p.slots[i].name,float(s.font),{MenuAction::save_select,int32_t(i)}))return false;
    if(p.offset&&!menu_tree_button(p.tree,c,row,panel,order++,s.previous,float(s.font),{MenuAction::save_previous,0}))return false;
    if(end<p.count&&!menu_tree_button(p.tree,c,row,panel,order++,s.next,float(s.font),{MenuAction::save_next,0}))return false;
    return menu_tree_button(p.tree,c,row,panel,order++,s.back,float(s.font),{MenuAction::back,0})&&menu_tree_layout(p.tree,c);
}
}
bool save_page_show(SavePage &p,Client &c,bool failure){
    if(p.tree.world||p.slots||!c.config->saves.enabled||!c.save_directory)return false;
    const uint32_t capacity=c.config->saves.slots;p.slots=static_cast<SaveSlot *>(calloc(capacity,sizeof(SaveSlot)));
    if(!p.slots)return false;
    const bool listed=save_slot_list(c,p.slots,capacity,&p.count);p.error=failure||!listed;
    if(build(p,c))return true;
    save_page_close(p);return false;
}
void save_page_close(SavePage &p){menu_tree_destroy(p.tree);free(p.slots);p={};}
MenuIntent save_page_intent(SavePage &p,Client &c,MenuIntent i){
    if(i.action==MenuAction::save_previous){if(p.offset>=c.config->session_menu.rows)p.offset-=c.config->session_menu.rows;}
    else if(i.action==MenuAction::save_next){if(p.count-p.offset>c.config->session_menu.rows)p.offset+=c.config->session_menu.rows;}
    else if(i.action==MenuAction::save_select){if(i.index<0||uint32_t(i.index)>=p.count)return {MenuAction::error};return i;}
    else return i;
    menu_tree_destroy(p.tree);return build(p,c)?MenuIntent{}:MenuIntent{MenuAction::error};
}
}
