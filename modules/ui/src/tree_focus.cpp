#include "tree_internal.hpp"
#include <math.h>

namespace veingine::ui::tree_detail {
namespace {
bool eligible(const UiTree *t,uint32_t n){
    if(n==none)return false;
    const auto &r=t->records[n];
    return shown(r)&&!r.disabled&&r.focus&&r.focus->enabled&&within(t,n,t->modal)&&
           r.computed.rect.width>0&&r.computed.rect.height>0;
}
struct Interval {double begin,end;};
bool clip(Interval &v,double begin,double end){
    v.begin=fmax(v.begin,begin);v.end=fmin(v.end,end);return v.end>v.begin;
}
bool reveal_axis(Interval &v,float origin,float extent,Overflow overflow,float current,float limit,
                 float *offset,bool commit,bool &changed){
    if(overflow==Overflow::Visible)return true;
    const double begin=origin,end=double(origin)+extent;
    if(end<=begin)return false;
    if(overflow==Overflow::Scroll&&offset&&limit>0){
        // Geometry is from the last successful layout, not a queued wheel
        // write. Never overwrite a distinct outstanding scroll adjustment.
        if(!isfinite(*offset)||float(fmin(limit,fmax(0.,*offset)))!=current)return false;
        double delta=0;
        if(v.end-v.begin<=end-begin){
            if(v.begin<begin)delta=v.begin-begin;
            else if(v.end>end)delta=v.end-end;
        }else if(v.end<=begin)delta=v.end-end;
        else if(v.begin>=end)delta=v.begin-begin;
        const float next=float(fmin(limit,fmax(0.,double(current)+delta)));
        const double actual=double(next)-current;
        v.begin-=actual;v.end-=actual;
        if(next!=current){changed=true;if(commit)*offset=next;}
    }
    return clip(v,begin,end);
}
bool reveal_scroll(UiTree *t,uint32_t n,bool commit){
    const auto &target=t->records[n];
    if(target.virtual_row||target.virtual_list)return false;
    const auto box=target.computed.rect;
    Interval x{box.x,double(box.x)+box.width},y{box.y,double(box.y)+box.height};
    bool changed=false;
    bool outside_anchor=anchored_popup(target);
    // Work from the target outwards; each inner clip moves with its scroll
    // ancestors. An anchored overlay is re-positioned (and may flip) rather
    // than simply translated: never scroll ancestors across that boundary.
    // Its own scrollable content remains eligible.
    for(uint32_t p=target.parent;p!=none;p=t->records[p].parent){
        const auto &r=t->records[p];
        // Recycling needs the virtual-list-specific seek and binding path.
        if(r.virtual_list||r.virtual_row)return false;
        const auto &c=r.computed;
        auto *scroll=!outside_anchor&&within(t,p,t->modal)?r.scroll:nullptr;
        if(!reveal_axis(x,c.content.x,c.content.width,r.node->overflow_x,c.scroll.x,c.max_scroll.x,
                        scroll?&scroll->x:nullptr,commit,changed)||
           !reveal_axis(y,c.content.y,c.content.height,r.node->overflow_y,c.scroll.y,c.max_scroll.y,
                        scroll?&scroll->y:nullptr,commit,changed))return false;
        outside_anchor=outside_anchor||anchored_popup(r);
    }
    return changed&&clip(x,t->viewport.x,double(t->viewport.x)+t->viewport.width)&&
           clip(y,t->viewport.y,double(t->viewport.y)+t->viewport.height);
}
} // namespace
bool focusable(const UiTree *t,uint32_t n){
    if(!eligible(t,n))return false;
    const auto &r=t->records[n];
    const auto visible=detail::intersection(r.computed.rect,r.computed.clip);
    return visible.width>0&&visible.height>0;
}
void set_focus(UiTree *t,ecs::EcsEntity e){
    if(!same(t->focused,e))detail::preedit_clear(t->preedit);
    t->focused=e;
}
uint32_t focused_index(const UiTree *t){return t->focused.generation?record_index(t,t->focused):none;}
bool choose_focus(UiTree *t,bool backwards,bool reveal){
    if(!t->count){tree_detail::set_focus(t,{});return false;}
    const uint32_t previous=focused_index(t);
    uint32_t i=backwards?0:t->count-1;
    if(previous!=none)for(uint32_t p=0;p<t->count;++p)if(t->paint[p]==previous){i=p;break;}
    for(uint32_t checked=0;checked<t->count;++checked){
        i=backwards?(i?i-1:t->count-1):(i+1==t->count?0:i+1);
        const uint32_t n=t->paint[i];
        if(focusable(t,n)){tree_detail::set_focus(t,t->records[n].entity);return false;}
        if(!reveal||!eligible(t,n)||!t->records[n].focus->reveal_on_tab||!reveal_scroll(t,n,false))continue;
        // No structural changes or intervening callbacks; the second pass
        // commits the same validated plan without allocating a path buffer.
        if(!reveal_scroll(t,n,true))return false;
        tree_detail::set_focus(t,t->records[n].entity);t->valid=false;return true;
    }
    tree_detail::set_focus(t,{});return false;
}
void validate_focus(UiTree *t){
    if(!focusable(t,focused_index(t)))tree_detail::set_focus(t,{});
    const auto focused=focused_index(t);
    if(focused==none||!t->records[focused].text_field)detail::preedit_clear(t->preedit);
    if(!t->focused.generation&&t->modal!=none){
        if(combo_trigger(t,t->modal)!=none){
            const auto selected=t->records[t->modal].radio_group->selected;
            if(selected.generation&&focusable(t,record_index(t,selected)))tree_detail::set_focus(t,selected);
        }
        if(!t->focused.generation)choose_focus(t,false);
    }
}
} // namespace veingine::ui::tree_detail
namespace veingine::ui {
using tree_detail::focusable;using tree_detail::focused_index;
TreeStatus ui_tree_focus(UiTree *t,ecs::EcsEntity e){
    if(!tree_detail::current(t))return TREE_STALE;
    if(!e.generation){if(t->focused.generation)tree_detail::tooltip_reset(t);tree_detail::set_focus(t,{});return TREE_OK;}
    if(!focusable(t,tree_detail::record_index(t,e)))return TREE_INVALID;
    if(!tree_detail::same(t->focused,e))tree_detail::tooltip_reset(t);
    tree_detail::set_focus(t,e);return TREE_OK;
}
ecs::EcsEntity ui_tree_focused(const UiTree *t){return tree_detail::current(t)&&focusable(t,focused_index(t))?t->focused:ecs::EcsEntity{};}
bool ui_tree_preedit_active(const UiTree *t){return ui_tree_focused(t).generation&&t->records[focused_index(t)].text_field&&t->preedit.length;}
} // namespace veingine::ui
