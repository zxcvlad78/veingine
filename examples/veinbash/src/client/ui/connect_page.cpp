#include "client/ui/connect_page.hpp"
#include "client/app/util.hpp"
#include "content/map_seed.hpp"
#include "veingine/net/socket.hpp"
#include <string.h>
namespace veingine::examples::veinbash::client {
namespace {
bool validate(ConnectPage &p){
    uint32_t port{};
    p.validated_port=0;
    net::NetAddress endpoint{};
    if(p.unsupported_content||!parse_map_seed(p.port,&port)||!port||port>UINT16_MAX||
       net::net_tcp_endpoint(&endpoint,p.address,uint16_t(port),false).status!=net::net_ok||
       (!net::net_address_is_loopback(&endpoint)&&!p.secure_remote))return false;
    p.validated_port=uint16_t(port);return true;
}
bool refresh(ConnectPage &p,MenuTree &m,Client &c,bool show_invalid){
    const auto &style=c.config->menu;const bool valid=validate(p);
    strcpy(p.status,p.unsupported_content?style.connect_mods:(p.failed?style.connect_failed:(!valid&&show_invalid?style.connect_invalid:style.connect_scope)));
    auto *text=static_cast<ui::Text *>(ecs::ecs_get(m.world,p.note,m.ids.text));
    auto *tint=static_cast<ui::TextColor *>(ecs::ecs_get(m.world,p.note,m.ids.text_color));
    if(!text||!tint)return false;
    text->length=strlen(p.status);tint->color=color(p.unsupported_content||p.failed||(!valid&&show_invalid)?c.config->colors.ui_warning:c.config->colors.ui_text);
    m.layout_dirty=true;m.presented=false;return true;
}
}
bool connect_page_show(ConnectPage &p,MenuTree &m,Client &c,bool unsupported,bool secure_remote){
    const auto &style=c.config->menu;p.unsupported_content=unsupported;p.secure_remote=secure_remote;
    if(!*p.address)strcpy(p.address,style.connect_host);
    if(!menu_tree_create(m,c,16))return false;
    ecs::EcsEntity panel{},heading{};ui::Node row{};row.height=ui::px(float(style.title_height));
    if(!menu_tree_panel(m,c,float(style.connect_height),&panel)||!menu_tree_node(m,row,panel,0,&heading)||
       !menu_tree_label(m,c,heading,style.connect_title,float(style.map_font),color(c.config->colors.ui_accent)))return false;
    row.height=ui::px(float(style.settings_row_height));row.flex_direction=ui::FlexDirection::Row;row.align_items=ui::Align::Stretch;row.justify_content=ui::Justify::SpaceBetween;
    ui::Node cell{};cell.height=ui::percent(100);cell.width=ui::percent(48);
    auto field=[&](int32_t order,const char *label,char *buffer,size_t bytes,MenuAction action){
        ecs::EcsEntity line{},caption{},input{};
        return menu_tree_node(m,row,panel,order,&line)&&menu_tree_node(m,cell,line,0,&caption)&&
            menu_tree_label(m,c,caption,label,float(style.settings_font),color(c.config->colors.ui_text))&&
            menu_tree_text_field(m,c,cell,line,1,buffer,bytes,float(style.settings_font),{action},&input);
    };
    if(!field(1,style.address_label,p.address,sizeof(p.address),MenuAction::address_change)||
       !field(2,style.port_label,p.port,sizeof(p.port),MenuAction::port_change))return false;
    ui::Node status_node{};status_node.height=ui::px(float(style.settings_row_height));
    strcpy(p.status,style.connect_scope);
    if(!menu_tree_node(m,status_node,panel,3,&p.note)||!menu_tree_label(m,c,p.note,p.status,float(style.settings_font),color(c.config->colors.ui_text)))return false;
    ecs::EcsEntity buttons{};
    if(!menu_tree_node(m,row,panel,4,&buttons)||!menu_tree_button(m,c,cell,buttons,0,style.cancel_label,float(style.settings_font),{MenuAction::back})||
       !menu_tree_button(m,c,cell,buttons,1,style.connect_button,float(style.settings_font),{MenuAction::connect_submit})||
       !refresh(p,m,c,false)||!menu_tree_layout(m,c)||!SDL_StartTextInput(c.window.handle))return false;
    p.window=c.window.handle;return true;
}
void connect_page_hide(ConnectPage &p,MenuTree &m){
    if(p.window)SDL_StopTextInput(p.window);
    p.window=nullptr;p.note={};menu_tree_destroy(m);
}
MenuIntent connect_page_intent(ConnectPage &p,MenuTree &m,Client &c,MenuIntent i){
    if(i.action==MenuAction::address_change||i.action==MenuAction::port_change){p.failed=false;return refresh(p,m,c,true)?MenuIntent{}:MenuIntent{MenuAction::error};}
    if(i.action==MenuAction::connect_submit&&!validate(p))return refresh(p,m,c,true)?MenuIntent{}:MenuIntent{MenuAction::error};
    return i;
}
}
