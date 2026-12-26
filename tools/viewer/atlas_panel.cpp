#include "atlas_panel.hpp"
#include "atlas_preview.hpp"
#include "view_widgets.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>
namespace veingine::tools::viewer {
namespace {
using namespace widgets;
AtlasPreview *context(View &v){
    const auto &p=*v.preview;return p.state==PREVIEW_READY&&p.type&&p.type->atlas_controls?static_cast<AtlasPreview *>(p.type->context):nullptr;
}

bool disabled(View &v,EcsEntity e,bool value){
    const auto *old=get<Disabled>(v,e,v.ids.disabled);return old&&(old->disabled==value||
        (set(v,e,v.ids.disabled,Disabled{value})&&set(v,e,v.ids.text_color,TextColor{value?v.colors.muted:v.colors.text})));
}
}
bool atlas_panel_create(View &v,ecs::EcsEntity parent,int order){
    auto &p=v.atlas;Node body{};body.display=Display::None;body.flex_direction=FlexDirection::Column;
    body.row_gap=px(4);body.flex_shrink=0;body.overflow_x=Overflow::Clip;
    EcsEntity title{},key_row{},controls{},speed_row{};Node row=h(30);row.column_gap=px(5);
    if(!spawn(v,parent,order,body,&p.body)||!label(v,p.body,0,&title,"ATLAS TEXTURE · EXACT PACKAGE KEY",14,v.colors.muted,20)||
       !spawn(v,p.body,1,row,&key_row)||!field(v,key_row,0,&p.texture,p.key,sizeof(p.key))||
       !button(v,key_row,1,&p.attach,"Attach",30,80)||!button(v,key_row,2,&p.pick,"Pick",30,66)||!label(v,p.body,2,&p.active,"",13,v.colors.muted,20)||
       !label(v,p.body,3,&p.message,"",13,v.colors.accent,20)||!spawn(v,p.body,4,row,&controls)||
       !button(v,controls,0,&p.previous,"< Clip",30,70)||!button(v,controls,1,&p.next,"Clip >",30,70)||
       !button(v,controls,2,&p.play,p.play_text,30,75)||!button(v,controls,3,&p.reverse,p.rate_text,30,90)||
       !button(v,controls,4,&p.loop,p.loop_text,30,92)||!label(v,p.body,5,&p.metadata,"",14,v.colors.muted,22)||
       !spawn(v,p.body,6,h(24),&p.seek)||!add(v,p.seek,v.ids.slider,Slider{0,1,0,0,.01f})||
       !add(v,p.seek,v.ids.disabled,Disabled{true})||
       !spawn(v,p.body,7,row,&speed_row)||!label(v,speed_row,0,&p.speed_label,"",14,v.colors.muted,24))return false;
    const auto *speed_label=get<Node>(v,p.speed_label,v.ids.node);if(!speed_label)return false;
    Node speed_text=*speed_label;speed_text.width=px(110);
    Node speed= h(24);speed.flex_grow=1;speed.min_width=px(0);
    if(!set(v,p.speed_label,v.ids.node,speed_text)||!spawn(v,speed_row,1,speed,&p.speed)||
       !add(v,p.speed,v.ids.slider,Slider{.25f,4,1,.25f,.25f})||!add(v,p.speed,v.ids.disabled,Disabled{true}))return false;
    const SliderStyle style{v.colors.normal,v.colors.selected,v.colors.accent,v.colors.hover,v.colors.selected,
        v.colors.panel,v.colors.muted,v.colors.muted,v.colors.border,v.colors.accent,8,14,1};
    if(!add(v,p.seek,v.ids.slider_style,style)||!add(v,p.speed,v.ids.slider_style,style))return false;
    const auto *old=get<Node>(v,p.texture,v.ids.node);if(!old)return false;
    Node input=*old;input.flex_grow=1;input.min_width=px(0);input.height=px(30);
    if(!set(v,p.texture,v.ids.node,input))return false;
    const EcsEntity labels[]{p.active,p.message,p.metadata};
    for(auto e:labels)if(!set(v,e,v.ids.text_layout,TextLayout{TextAlign::Left,true,true}))return false;
    const EcsEntity buttons[]{p.previous,p.next,p.play,p.reverse,p.loop};
    for(auto b:buttons)if(!add(v,b,v.ids.disabled,Disabled{true})||!set(v,b,v.ids.text_color,TextColor{v.colors.muted}))return false;
    return true;
}
bool atlas_panel_sync(View &v){
    auto &p=v.atlas;auto *m=context(v);const bool shown=m!=nullptr;
    if(shown!=p.shown){p.shown=shown;if(!display(v,p.body,shown))return false;}
    if(!m){p.picking=false;return true;}
    const auto *data=atlas_preview_data(*m);const double duration=atlas_preview_duration(*m);
    const bool valid=duration>0&&m->player.revision;
    char meta[sizeof(p.meta_text)],active[sizeof(p.active_text)],speed[sizeof(p.speed_text)];
    snprintf(speed,sizeof(speed),"Rate %.2fx",double(m->player.rate));
    if(valid){
        const auto &clip=data->clips[m->player.clip];
        snprintf(meta,sizeof(meta),"Clip %u/%u · Frame %u/%u · %.3f / %.3f s",m->player.clip+1,data->clip_count,
                 m->player.frame+1,clip.frame_count,m->player.time,duration);
        const auto &image=v.preview->image;
        if(image.texture){
            const size_t used=strlen(meta);
            snprintf(meta+used,sizeof(meta)-used," · %.4g x %.4g px",double(image.width)*image.uv[2],double(image.height)*image.uv[3]);
        }
    }else snprintf(meta,sizeof(meta),"No valid sampled clip; choose a clip after reload.");
    snprintf(active,sizeof(active),"Active: %s",m->texture_key?m->texture_key:"(none)");
    if(!disabled(v,p.previous,!data||(data->clip_count<=1&&valid))||!disabled(v,p.next,!data||(data->clip_count<=1&&valid))||
       !disabled(v,p.play,!valid)||!disabled(v,p.reverse,!valid)||!disabled(v,p.loop,!valid))return false;
    const auto *old=get<Slider>(v,p.seek,v.ids.slider);const auto *d=get<Disabled>(v,p.seek,v.ids.disabled);
    if(!old||!d)return false;
    const float fraction=valid?float(m->player.time/duration):0;
    if(old->value!=fraction){auto next=*old;next.value=fraction;next.changed=false;if(!set(v,p.seek,v.ids.slider,next))return false;}
    if(d->disabled!=!valid&&!set(v,p.seek,v.ids.disabled,Disabled{!valid}))return false;
    const auto *rate=get<Slider>(v,p.speed,v.ids.slider);const auto *rate_disabled=get<Disabled>(v,p.speed,v.ids.disabled);
    if(!rate||!rate_disabled)return false;
    if(rate->value!=fabsf(m->player.rate)){auto next=*rate;next.value=fabsf(m->player.rate);next.changed=false;if(!set(v,p.speed,v.ids.slider,next))return false;}
    if(rate_disabled->disabled!=!valid&&!set(v,p.speed,v.ids.disabled,Disabled{!valid}))return false;
    return sync_text(v,p.speed_label,p.speed_text,speed)&&sync_text(v,p.active,p.active_text,active)&&sync_text(v,p.metadata,p.meta_text,meta)&&
           sync_text(v,p.message,p.message_text,p.picking?"Pick a texture row in package contents. Esc cancels.":m->message)&&sync_text(v,p.play,p.play_text,m->player.playing?"Pause":"Play")&&
           sync_text(v,p.reverse,p.rate_text,m->player.rate<0?"Reverse":"Forward")&&sync_text(v,p.loop,p.loop_text,m->player.loop?"Loop":"Once");
}
bool atlas_panel_input(View &v,const ui::UiInput &in){
    auto *m=context(v);if(!m)return true;
    auto &p=v.atlas;const auto *field=get<TextField>(v,p.texture,v.ids.text_field);const auto *slider=get<Slider>(v,p.seek,v.ids.slider);
    const auto *rate=get<Slider>(v,p.speed,v.ids.slider);
    if(!field||!slider||!rate)return false;
    if(in.keys_pressed&UI_ESCAPE)p.picking=false;
    if(clicked(v,p.pick))p.picking=!p.picking;
    else if(clicked(v,p.attach)||field->submitted){if(atlas_preview_attach(*m,*v.preview,p.key))p.picking=false;}
    else if(clicked(v,p.previous))atlas_preview_step(*m,*v.preview,-1);
    else if(clicked(v,p.next))atlas_preview_step(*m,*v.preview,1);
    else if(clicked(v,p.play))m->player.playing=!m->player.playing;
    else if(clicked(v,p.reverse))m->player.rate=-m->player.rate;
    else if(clicked(v,p.loop)){m->player.loop=!m->player.loop;v.preview->redraw=true;}
    else if(slider->changed)atlas_preview_seek(*m,*v.preview,slider->value);
    else if(rate->changed)m->player.rate=copysignf(rate->value,m->player.rate);
    return style_button(v,p.pick,p.picking)&&style_button(v,p.attach)&&style_button(v,p.previous)&&style_button(v,p.next)&&
           style_button(v,p.play,m->player.playing)&&style_button(v,p.reverse,m->player.rate<0)&&style_button(v,p.loop,m->player.loop);
}
bool atlas_panel_choose(View &v,const assets::PackEntry &entry){
    auto *m=context(v);auto &p=v.atlas;
    if(!m||!p.picking)return false;
    // Keep an invalid row from changing the current inspected clip.
    const bool accepted=atlas_preview_attach(*m,*v.preview,entry.key);
    if(accepted){
        if(strlen(entry.key)<sizeof(p.key))strcpy(p.key,entry.key);
        else p.key[0]=0; // the selected TOC key is still retained by the adapter
    }
    p.picking=false;return style_button(v,p.pick);
}

}
