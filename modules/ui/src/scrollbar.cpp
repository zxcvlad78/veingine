#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
namespace veingine::ui::tree_detail {
namespace {
const Scrollbar *config(const UiTree *t,const Record &r){
    return static_cast<const Scrollbar*>(ecs::ecs_get_const(t->world,r.entity,t->ids.scrollbar));
}
uint32_t target_index(const UiTree *t,const Scrollbar &s){
    if(!s.target.generation)return none;
    const auto n=record_index(t,s.target);
    return n!=none&&t->records[n].scroll?n:none;
}
const ScrollbarStyle *skin(const UiTree *t,const Record &r){
    return static_cast<const ScrollbarStyle*>(ecs::ecs_get_const(t->world,r.entity,t->ids.scrollbar_style));
}
bool style_valid(const ScrollbarStyle &s){
    const UiColor colors[]{s.track,s.thumb,s.hover,s.held,s.disabled_track,s.disabled_thumb,s.border,s.focus_border};
    for(auto c:colors)if(!detail::color_valid(c))return false;
    return isfinite(s.border_width)&&s.border_width>=0;
}
float extent(UiRect r,UiAxis axis){return axis==UI_VERTICAL?r.height:r.width;}
float origin(UiRect r,UiAxis axis){return axis==UI_VERTICAL?r.y:r.x;}
float coordinate(UiPoint p,UiAxis axis){return axis==UI_VERTICAL?p.y:p.x;}
float &offset(ScrollPosition &p,UiAxis axis){return axis==UI_VERTICAL?p.y:p.x;}
uint32_t popup_scope(const UiTree *t,uint32_t n){
    for(;n!=none;n=t->records[n].parent)if(t->records[n].popup)return n;
    return none;
}
struct Geometry {float origin{},length{},thumb{},travel{},maximum{},value{};};
Geometry geometry(const Scrollbar &s,const Record &bar,const Record &target){
    Geometry g{};g.origin=origin(bar.computed.content,s.axis);g.length=extent(bar.computed.content,s.axis);
    g.maximum=coordinate(target.computed.max_scroll,s.axis);g.value=coordinate(target.computed.scroll,s.axis);
    const double viewport=extent(target.computed.content,s.axis);
    if(g.length<=0||viewport<=0||g.maximum<=0){g.thumb=fmaxf(0,g.length);return g;}
    const double fraction=viewport/(viewport+g.maximum);
    g.thumb=float(fmin(g.length,fmax(s.min_thumb,double(g.length)*fraction)));
    g.travel=g.length-g.thumb;return g;
}
float thumb_start(const Geometry &g){return g.origin+(g.maximum>0?float(double(g.travel)*g.value/g.maximum):0.f);}
bool visible_record(const Record &r){
    const auto visible=detail::intersection(r.computed.rect,r.computed.clip);
    return shown(r)&&visible.width>0&&visible.height>0;
}
bool usable(const Record &bar,const Record &target,const Geometry &g){
    return !bar.disabled&&!target.disabled&&visible_record(bar)&&visible_record(target)&&g.maximum>0&&g.thumb>0&&g.travel>0;
}
uint64_t revision(const Record &r){return r.virtual_list?r.virtual_list->revision:0;}
bool matches(const ScrollbarGesture &d,const Scrollbar &s,const Record &target,const Geometry &g){
    return same(d.target,s.target)&&d.axis==s.axis&&d.revision==revision(target)&&d.origin==g.origin&&d.travel==g.travel&&d.maximum==g.maximum;
}
bool set_offset(Record &target,const Scrollbar &s,const Geometry &g,double value,bool *changed){
    const float next=float(fmin(g.maximum,fmax(0.,value)));
    if(!isfinite(next))return false;
    auto &out=offset(*target.scroll,s.axis);
    *changed=out!=next;if(*changed)out=next;
    return true;
}
}
uint32_t scrollbar_target(const UiTree *t,const Record &r,UiAxis *axis){
    const auto *s=config(t,r);if(!s||!s->target.generation)return none;
    const auto n=target_index(t,*s);if(n==none)return none;
    if(axis)*axis=s->axis;
    return n;
}
static bool scrollbar_valid(const UiTree *t,const Record &r){
    const auto *s=config(t,r);if(!s||!r.interaction||!r.focus||r.focus->activate_on_keys||r.scroll||
       r.slider||r.text_field||r.checkbox||r.radio||r.combo||r.radio_group||r.drag_source||r.drop_target||
       !s->target.generation||same(s->target,r.entity)||
       (s->axis!=UI_HORIZONTAL&&s->axis!=UI_VERTICAL)||!isfinite(s->min_thumb)||s->min_thumb<0||
       !isfinite(s->keyboard_step)||s->keyboard_step<0)return false;
    const auto n=target_index(t,*s);if(n==none)return false;
    const auto &target=t->records[n];
    if((s->axis==UI_VERTICAL?target.node->overflow_y:target.node->overflow_x)!=Overflow::Scroll)return false;
    const auto *v=skin(t,r);return !v||style_valid(*v);
}
bool scrollbar_structure(const UiTree *t,const Record &r){
    // Only actual sparse bars reach this pass. Ordinary controls retain the
    // original per-node validation path; no additional reducer checks.
    if(!scrollbar_valid(t,r))return false;
    const auto target=scrollbar_target(t,r),bar=record_index(t,r.entity);
    if(target==none||bar==none||popup_scope(t,bar)!=popup_scope(t,target))return false;
    for(uint32_t n=r.parent;n!=none;n=t->records[n].parent)if(n==target)return false;
    return true;
}
void scrollbar_layout(UiTree *t){
    if(t->scrollbar_count)for(uint32_t i=0;i<t->count;++i){
        auto &r=t->records[i];if(!r.scrollbar)continue;
        const auto *s=config(t,r);const auto n=s?target_index(t,*s):none;
        if(!s||n==none){r.disabled=true;continue;}
        auto &target=t->records[n];target.scroll_bound=true;const auto g=geometry(*s,r,target);
        r.disabled=!usable(r,target,g);
    }
    const auto &d=t->scrollbar_drag;
    if(!d.target.generation)return;
    const uint32_t bar=record_index(t,t->active);
    if(bar==none||!t->records[bar].scrollbar||t->records[bar].disabled||!within(t,bar,t->modal)){cancel_capture(t);return;}
    const auto &r=t->records[bar];const auto *s=config(t,r);const uint32_t n=s?target_index(t,*s):none;
    if(!s||n==none||!matches(d,*s,t->records[n],geometry(*s,r,t->records[n])))cancel_capture(t);
}
bool scrollbar_input(UiTree *t,Record &r,const UiInput &in,bool pointer,bool press,bool *changed){
    *changed=false;const auto *s=config(t,r);const auto n=s?target_index(t,*s):none;
    if(!s||n==none)return false;
    auto &target=t->records[n];const auto g=geometry(*s,r,target);
    if(!usable(r,target,g))return true;
    const float raw=offset(*target.scroll,s->axis);
    if(!isfinite(raw))return false;
    // Do not overwrite an external queued change that was not represented
    // by this layout. A bound wheel write already invalidates the layout.
    if(fminf(g.maximum,fmaxf(0,raw))!=g.value){
        if(pointer)cancel_capture(t);
        *changed=true;return true;
    }
    if(pointer){
        auto &d=t->scrollbar_drag;
        const float at=coordinate(in.mouse,s->axis);
        if(press){
            const float start=thumb_start(g);
            const bool inside=at>=start&&at<=start+g.thumb;
            d={s->target,revision(target),at,inside?at-start:g.thumb*.5f,g.origin,g.travel,g.maximum,s->axis};
            // Grabbing the actual thumb never changes the scroll value.
            if(inside)return true;
        }else{
            if(!matches(d,*s,target,g)){cancel_capture(t);return true;}
            if(d.pointer==at)return true;
            d.pointer=at;
        }
        return set_offset(target,*s,g,(double(at)-g.origin-d.grab)/g.travel*g.maximum,changed);
    }
    if(in.keys_pressed&UI_HOME)return set_offset(target,*s,g,0,changed);
    if(in.keys_pressed&UI_END)return set_offset(target,*s,g,g.maximum,changed);
    const uint32_t before=s->axis==UI_VERTICAL?UI_UP:UI_LEFT,after=s->axis==UI_VERTICAL?UI_DOWN:UI_RIGHT;
    if(s->keyboard_step>0&&in.keys_pressed&before)return set_offset(target,*s,g,double(g.value)-s->keyboard_step,changed);
    if(s->keyboard_step>0&&in.keys_pressed&after)return set_offset(target,*s,g,double(g.value)+s->keyboard_step,changed);
    return true;
}
bool scrollbar_draw(const UiTree *t,const Record &r,UiContext *ctx){
    const auto *s=config(t,r);const auto n=s?target_index(t,*s):none;if(!s||n==none)return false;
    const auto *authored=skin(t,r);if(authored&&!style_valid(*authored))return false;
    const auto &p=ctx->config.style;
    const ScrollbarStyle fallback{p.panel,p.accent,p.hover,p.active,p.panel,p.normal,p.border,p.accent,p.border_width};
    const auto &v=authored?*authored:fallback;
    const UiRect track=r.computed.content;const auto g=geometry(*s,r,t->records[n]);
    if(track.width<=0||track.height<=0)return true;
    UiRect thumb=track;
    if(s->axis==UI_VERTICAL){thumb.y=thumb_start(g);thumb.height=g.thumb;}
    else{thumb.x=thumb_start(g);thumb.width=g.thumb;}
    const auto fill=r.disabled?v.disabled_thumb:r.interaction->held?v.held:r.interaction->hovered?v.hover:v.thumb;
    const auto border=same(r.entity,t->focused)&&!r.disabled?v.focus_border:v.border;
    if(!ui_push_clip(ctx,track))return false;
    bool ok=ui_fill(ctx,track,r.disabled?v.disabled_track:v.track)&&ui_fill(ctx,thumb,fill);
    if(ok&&v.border_width>0)ok=ui_border(ctx,track,v.border_width,border);
    return ui_pop_clip(ctx)&&ok;
}
}
