#pragma once
#include "veingine/ui/tree.hpp"
#include "veingine/ecs/component.hpp"
#include <string.h>
namespace veingine::examples::veinbash::client {
template<typename T>bool overlay_add(ecs::EcsWorld *w,ecs::EcsEntity e,ecs::EcsComponent id,const T &value){
    return ecs::ecs_add(w,e,id,&value)==ecs::ECS_OK;
}
inline bool overlay_node(ecs::EcsWorld *w,const ui::UiComponents &ids,ui::Node n,ecs::EcsEntity parent,int32_t order,ecs::EcsEntity *out){
    return ui::ui_node_spawn(w,ids,n,{parent,order},out)==ecs::ECS_OK;
}
inline bool overlay_label(ecs::EcsWorld *w,const ui::UiComponents &ids,ecs::EcsEntity e,const ui::UiFont *font,
                          float size,const char *text,ui::UiColor color){
    return overlay_add(w,e,ids.text,ui::Text{text,strlen(text)})&&
           overlay_add(w,e,ids.text_font,ui::TextFont{font,size})&&
           overlay_add(w,e,ids.text_color,ui::TextColor{color})&&
           overlay_add(w,e,ids.text_layout,ui::TextLayout{ui::TextAlign::Left,true});
}
}
