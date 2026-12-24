#include "skinned_panel.hpp"
#include "view_widgets.hpp"
#include "mesh_preview.hpp"
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
using namespace widgets;
MeshPreview *mesh_context(View &v){
    const auto &p=*v.preview;
    return p.state==PREVIEW_READY&&p.type&&p.type->rig_controls?static_cast<MeshPreview *>(p.type->context):nullptr;
}
template<size_t N> bool sync_text(View &v,EcsEntity e,char (&buffer)[N],const char *text){
    if(strcmp(buffer,text)){snprintf(buffer,N,"%s",text);return set_text(v,e,buffer);}return true;
}
}
bool skinned_panel_create(View &v,ecs::EcsEntity parent,int order){
    auto &p=v.skinned;Node body{};body.display=Display::None;body.flex_direction=FlexDirection::Column;body.row_gap=px(5);body.flex_shrink=0;
    body.overflow_x=Overflow::Clip;
    EcsEntity title{},rig_row{},clip_row{};Node row=h(30);row.column_gap=px(6);
    if(!spawn(v,parent,order,body,&p.body)||!label(v,p.body,0,&title,"EXPLICIT RIG KEY (V2)",14,v.colors.muted,20)||
       !spawn(v,p.body,1,row,&rig_row)||!field(v,rig_row,0,&p.rig,p.key,sizeof(p.key))||!button(v,rig_row,1,&p.attach,"Attach rig",30,100)||
       !label(v,p.body,2,&p.message,"",14,v.colors.accent,24)||!spawn(v,p.body,3,row,&clip_row)||
       !button(v,clip_row,0,&p.previous,"< Clip",30,75)||!button(v,clip_row,1,&p.next,"Clip >",30,75)||
       !button(v,clip_row,2,&p.play,p.play_text,30,75)||!label(v,p.body,4,&p.clip_label,"",14,v.colors.muted,22)||!label(v,p.body,5,&p.active_label,"",13,v.colors.muted,20))return false;
    const auto *old=get<Node>(v,p.rig,v.ids.node);if(!old)return false;Node input=*old;input.flex_grow=1;input.min_width=px(0);input.height=px(30);
    if(!set(v,p.rig,v.ids.node,input))return false;
    const EcsEntity buttons[]{p.previous,p.next,p.play};for(auto b:buttons)if(!add(v,b,v.ids.disabled,Disabled{true})||!set(v,b,v.ids.text_color,TextColor{v.colors.muted}))return false;
    return true;
}
bool skinned_panel_sync(View &v){
    auto &p=v.skinned;auto *m=mesh_context(v);const bool shown=m!=nullptr;
    if(shown!=p.shown){p.shown=shown;if(!display(v,p.body,shown))return false;}
    if(!shown)return true;
    const auto *palette=mesh_preview_palette(*m);const bool ready=palette&&m->clip<palette->clip_count&&palette->clips;
    char clip[sizeof(p.clip_text)];
    if(ready){const auto &c=palette->clips[m->clip];snprintf(clip,sizeof(clip),"Clip %u / %u · %u frames @ %.3g Hz · %.3f s",m->clip+1,palette->clip_count,c.frame_count,double(c.sample_rate),double(c.frame_count)/c.sample_rate);}
    else snprintf(clip,sizeof(clip),"No compatible rig attached; geometry metadata only.");
    const EcsEntity buttons[]{p.previous,p.next,p.play};for(auto b:buttons){
        const bool disabled=!ready||(b==p.play?palette->clips[m->clip].frame_count<=1:palette->clip_count<=1);
        const auto *old=get<Disabled>(v,b,v.ids.disabled);if(!old)return false;
        if(old->disabled!=disabled){if(!set(v,b,v.ids.disabled,Disabled{disabled})||!set(v,b,v.ids.text_color,TextColor{disabled?v.colors.muted:v.colors.text}))return false;}
    }
    char active[sizeof(p.active_text)];snprintf(active,sizeof(active),"Active: %s",m->active_rig_key?m->active_rig_key:"(none)");
    return sync_text(v,p.active_label,p.active_text,active)&&sync_text(v,p.message,p.message_text,m->rig_message)&&sync_text(v,p.clip_label,p.clip_text,clip)&&
           sync_text(v,p.play,p.play_text,m->playing?"Pause":"Play");
}
bool skinned_panel_input(View &v){
    auto &p=v.skinned;auto *m=mesh_context(v);if(!m)return true;
    const auto *field=get<TextField>(v,p.rig,v.ids.text_field);if(!field)return false;
    if(clicked(v,p.attach)||field->submitted)mesh_preview_attach(*m,p.key);
    else if(clicked(v,p.previous))mesh_preview_step_clip(*m,*v.preview,-1);
    else if(clicked(v,p.next))mesh_preview_step_clip(*m,*v.preview,1);
    else if(clicked(v,p.play))mesh_preview_toggle(*m);
    return style_button(v,p.attach)&&style_button(v,p.previous)&&style_button(v,p.next)&&style_button(v,p.play,m->playing);
}
}
