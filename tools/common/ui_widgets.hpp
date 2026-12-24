#pragma once
#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include <string.h>
namespace veingine::tools::widgets {
struct Palette {ui::UiColor canvas,panel,normal,hover,selected,text,muted,accent,border;};
struct Surface {ecs::EcsWorld *world{};ui::UiTree *tree{};ui::UiComponents ids{};const ui::UiFont *font{};Palette colors{};};
using namespace ui;
using namespace ecs;
template<class S,class T> bool add(S &v,EcsEntity e,EcsComponent type,const T &value){return ecs_add(v.world,e,type,&value)==ECS_OK;}
template<class S,class T> bool set(S &v,EcsEntity e,EcsComponent type,const T &value){return ecs_set(v.world,e,type,&value)==ECS_OK;}
template<class T,class S> const T *get(const S &v,EcsEntity e,EcsComponent type){return static_cast<const T *>(ecs_get_const(v.world,e,type));}
template<class S> bool spawn(S &v,EcsEntity p,int order,Node n,EcsEntity *out){return ui_node_spawn(v.world,v.ids,n,{p,order},out)==ECS_OK;}
inline Node h(float height){Node n{};n.height=px(height);n.flex_shrink=0;n.overflow_x=Overflow::Clip;return n;}
inline Node panel(){Node n{};n.flex_direction=FlexDirection::Column;n.row_gap=px(8);n.padding=all(px(14));n.border=all(px(1));n.min_height=px(0);return n;}
template<class S> bool paint(S &v,EcsEntity e,UiColor c,bool border=false){return add(v,e,v.ids.background,BackgroundColor{c})&&(!border||add(v,e,v.ids.border,BorderColor{v.colors.border}));}
template<class S> bool text(S &v,EcsEntity e,const char *s,float size,UiColor color,TextAlign align=TextAlign::Left){
    return add(v,e,v.ids.text,Text{s,strlen(s)})&&add(v,e,v.ids.text_font,TextFont{v.font,size})&&
        add(v,e,v.ids.text_color,TextColor{color})&&add(v,e,v.ids.text_layout,TextLayout{align,true});
}
template<class S> bool label(S &v,EcsEntity p,int order,EcsEntity *out,const char *s,float size,UiColor color,float height=26){return spawn(v,p,order,h(height),out)&&text(v,*out,s,size,color);}
template<class S> bool button(S &v,EcsEntity p,int order,EcsEntity *out,const char *s,float height,float width=0){
    Node n=h(height);n.padding={px(3),px(9),px(3),px(9)};n.border=all(px(1));if(width>0)n.width=px(width);
    return spawn(v,p,order,n,out)&&paint(v,*out,v.colors.normal,true)&&text(v,*out,s,15,v.colors.text)&&add(v,*out,v.ids.interaction,Interaction{});
}
template<class S> bool field(S &v,EcsEntity p,int order,EcsEntity *out,char *bytes,size_t capacity){
    Node n=h(35);n.padding=all(px(7));n.border=all(px(1));
    return spawn(v,p,order,n,out)&&paint(v,*out,v.colors.normal,true)&&add(v,*out,v.ids.text_font,TextFont{v.font,16})&&
        add(v,*out,v.ids.text_color,TextColor{v.colors.text})&&add(v,*out,v.ids.text_field,TextField{bytes,capacity})&&
        add(v,*out,v.ids.text_field_style,TextFieldStyle{v.colors.selected,v.colors.text,v.colors.muted,1});
}
template<class S> bool set_text(S &v,EcsEntity e,const char *s){return set(v,e,v.ids.text,Text{s,strlen(s)});}
template<class S> bool clicked(const S &v,EcsEntity e){const auto *i=get<Interaction>(v,e,v.ids.interaction);return i&&i->clicked;}
template<class S> bool style_button(S &v,EcsEntity e,bool selected=false){
    const auto *i=get<Interaction>(v,e,v.ids.interaction);
    return set(v,e,v.ids.background,BackgroundColor{selected?v.colors.selected:i&&i->hovered?v.colors.hover:v.colors.normal});
}
template<class S> bool display(S &v,EcsEntity e,bool show){const auto *old=get<Node>(v,e,v.ids.node);if(!old)return false;Node n=*old;n.display=show?Display::Flex:Display::None;return set(v,e,v.ids.node,n);}
}
