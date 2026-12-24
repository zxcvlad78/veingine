#include "tree_internal.hpp"
#include "veingine/ui/box.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
namespace veingine::ui {
bool detail::choice_toggle(bool &value,bool activated){if(activated)value=!value;return activated;}
bool detail::choice_mark(UiContext *ctx,UiRect box,bool checked,bool radio,UiColor fill,UiColor border,UiColor mark,float border_width){
    const float edge=fminf(box.width,box.height);
    if(edge<=0)return true;
    const float radius=radio?edge*.5f:0;
    const float width=fminf(border_width,edge*.5f);
    if(!ui_box(ctx,box,fill,border,{width,width,width,width},{radius,radius,radius,radius}))return false;
    if(!checked)return true;
    if(radio){
        const float gap=edge*.25f,d=edge-2*gap,r=d*.5f;
        return ui_box(ctx,{box.x+gap,box.y+gap,d,d},mark,mark,{},{r,r,r,r});
    }
    // Normalized check glyph geometry, independent of skin and logical size.
    const UiPoint start{box.x+edge*.20f,box.y+edge*.50f},joint{box.x+edge*.43f,box.y+edge*.72f},end{box.x+edge*.80f,box.y+edge*.27f};
    const float stroke=edge*.12f;
    return ui_line(ctx,start,joint,stroke,mark)&&ui_line(ctx,joint,end,stroke,mark);
}
namespace tree_detail {
uint32_t combo_trigger(const UiTree *t,uint32_t group){
    if(group==none||group>=t->count)return none;
    const auto &r=t->records[group];if(r.parent==none)return none;
    const auto &parent=t->records[r.parent];
    return parent.combo&&same(parent.combo->popup,r.entity)?r.parent:none;
}
bool choice_style_valid(const ChoiceStyle &s){
    const UiColor colors[]{s.normal,s.hover,s.held,s.disabled,s.mark,s.disabled_mark,s.border,s.focus_border};
    for(auto c:colors)if(!detail::color_valid(c))return false;
    return isfinite(s.indicator_size)&&s.indicator_size>=0&&isfinite(s.border_width)&&s.border_width>=0;
}
namespace {
struct ChoicePaint {
    UiRect box;
    UiColor fill,border,mark;
    float edge,border_width;
};
bool paint_choice(const UiTree *t,const Record &r,UiContext *ctx,ChoicePaint *out){
    const auto *skin=static_cast<const ChoiceStyle *>(ecs::ecs_get_const(t->world,r.entity,t->ids.choice_style));
    const auto &p=ctx->config.style;
    const ChoiceStyle fallback{p.normal,p.hover,p.active,p.panel,p.accent,p.border,p.border,p.accent,0,p.border_width};
    const auto &s=skin?*skin:fallback;if(!choice_style_valid(s))return false;
    const auto box=r.computed.content;
    float edge=fminf(box.width,box.height);if(s.indicator_size>0)edge=fminf(edge,s.indicator_size);
    *out={box,r.disabled?s.disabled:r.interaction->held?s.held:r.interaction->hovered?s.hover:s.normal,
        same(r.entity,t->focused)&&!r.disabled?s.focus_border:s.border,r.disabled?s.disabled_mark:s.mark,edge,s.border_width};
    return true;
}
bool label(UiContext *ctx,const UiTree *t,const Record &r,ecs::EcsEntity source,ChoicePaint p){
    const auto &box=p.box;
    if(!source.generation||box.width<=p.edge||box.height<=0)return true;
    const auto *text=static_cast<const Text *>(ecs::ecs_get_const(t->world,source,t->ids.text));
    const auto *font=static_cast<const TextFont *>(ecs::ecs_get_const(t->world,r.entity,t->ids.text_font));
    const auto *color=static_cast<const TextColor *>(ecs::ecs_get_const(t->world,r.entity,t->ids.text_color));
    float scale{};if(!text||!text_scale(font,&scale)||!ui_push_clip(ctx,{box.x,box.y,box.width-p.edge,box.height}))return false;
    const auto size=ui_measure_text(*font->font,text->bytes,text->length);
    const bool ok=ui_text_scaled(ctx,*font->font,{box.x,box.y+fmaxf(0,(box.height-size.y*scale)*.5f)},text->bytes,text->length,
        r.disabled?p.mark:color?color->color:ctx->config.style.text,scale);
    const bool popped=ui_pop_clip(ctx);return ok&&popped;
}
}
bool choice_draw(const UiTree *t,const Record &r,UiContext *ctx){
    ChoicePaint p{};if(!paint_choice(t,r,ctx,&p))return false;
    const auto box=p.box;const float edge=p.edge;
    const bool checked=r.checkbox?r.checkbox->checked:same(t->records[r.parent].radio_group->selected,r.entity);
    const bool option=r.radio&&combo_trigger(t,r.parent)!=none;
    const float x=option?box.x+box.width-edge:box.x+(box.width-edge)*.5f;
    if(option&&(!ui_fill(ctx,r.computed.rect,p.fill)||!ui_border(ctx,r.computed.rect,p.border_width,p.border)))return false;
    return detail::choice_mark(ctx,{x,box.y+(box.height-edge)*.5f,edge,edge},checked,r.radio!=nullptr,p.fill,p.border,p.mark,p.border_width)&&
           (!option||label(ctx,t,r,r.entity,p));
}
bool combo_draw(const UiTree *t,const Record &r,UiContext *ctx){
    ChoicePaint p{};if(!paint_choice(t,r,ctx,&p))return false;
    if(!ui_fill(ctx,r.computed.rect,p.fill)||!ui_border(ctx,r.computed.rect,p.border_width,p.border))return false;
    const auto box=p.box;const float edge=p.edge;
    const float x=box.x+box.width-edge*.5f,y=box.y+box.height*.5f;
    const auto group=record_index(t,r.combo->popup);if(group==none)return false;
    const auto &list=t->records[group];
    const float direction=list.popup->open?-1.f:1.f;
    if(edge>0&&(!ui_line(ctx,{x-edge*.25f,y-direction*edge*.12f},{x,y+direction*edge*.12f},edge*.08f,p.mark)||
                !ui_line(ctx,{x,y+direction*edge*.12f},{x+edge*.25f,y-direction*edge*.12f},edge*.08f,p.mark)))return false;
    return label(ctx,t,r,list.radio_group->selected,p);
}
}
}
