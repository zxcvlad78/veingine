#include "tree_internal.hpp"
#include <math.h>
namespace veingine::ui::tree_detail {
namespace {
bool token_valid(const DragToken &t){return t.type&&t.revision;}
bool token_equal(const DragToken &a,const DragToken &b){
    return a==b;
}
bool endpoint_equal(const UiDragEndpoint &a,const UiDragEndpoint &b){
    return same(a.entity,b.entity)&&token_equal(a.token,b.token);
}
bool present(const UiTree *t,uint32_t n){
    if(n==none||!shown(t->records[n])||t->records[n].disabled||!within(t,n,t->modal))return false;
    const auto &r=t->records[n];const auto b=detail::intersection(r.computed.rect,r.computed.clip);
    return b.width>0&&b.height>0;
}
const DragSource *source_live(const UiTree *t){
    const auto &e=t->drag.view.source;
    if(!e.entity.generation||!same(t->active,e.entity))return nullptr;
    const auto n=record_index(t,e.entity);
    if(n==none||!shown(t->records[n])||t->records[n].disabled||!within(t,n,t->modal))return nullptr;
    const auto *s=t->records[n].drag_source;
    if(!s||!s->enabled||!drag_source_valid(*s)||!token_equal(s->token,e.token))return nullptr;
    if(present(t,n))return s;
    // A stable non-recycled item in a scroll pane may remain captured after
    // an already-started drag scrolls it out of view. Still require the same
    // entity/token/modal and actual visible layout; hiding/rebinding cancels.
    if(!s->retain_when_scrolled||!t->drag.view.dragging)return nullptr;
    for(uint32_t p=t->records[n].parent;p!=none;p=t->records[p].parent){
        const auto &r=t->records[p];
        if(r.scroll&&(r.computed.max_scroll.x>0||r.computed.max_scroll.y>0))return s;
    }
    return nullptr;
}
UiDragEndpoint target_at(const UiTree *t,ecs::EcsEntity e,UiPoint point){
    if(!e.generation||same(e,t->drag.view.source.entity))return {};
    const auto n=record_index(t,e);if(!present(t,n)||!hit(t->records[n],point))return {};
    const auto *d=t->records[n].drop_target;
    return d&&d->enabled&&drop_target_valid(*d)&&d->accepted_type==t->drag.view.source.token.type?UiDragEndpoint{e,d->token}:UiDragEndpoint{};
}
}
bool shown(const Record &r){return r.computed.laid_out&&r.computed.visible;}
bool hit(const Record &r,UiPoint point){return shown(r)&&detail::contains(detail::intersection(r.computed.rect,r.computed.clip),point);}
void cancel_capture(UiTree *t){
    if(t->pointer_down||t->active.generation)t->suppress_pointer=true;
    t->active={};t->drag={};t->scrollbar_drag={};
}
bool drag_source_valid(const DragSource &s){
    if(!s.enabled)return true;
    if(!token_valid(s.token)||!isfinite(s.threshold)||s.threshold<=0)return false;
    if(!s.preview.texture)return true;
    const auto &p=s.preview;
    return detail::uv_valid(p.uv)&&p.intrinsic.x>0&&p.intrinsic.y>0&&isfinite(p.intrinsic.x)&&isfinite(p.intrinsic.y)&&
        isfinite(s.preview_offset.x)&&isfinite(s.preview_offset.y)&&detail::color_valid(p.tint);
}
bool drop_target_valid(const DropTarget &d){return !d.enabled||(d.accepted_type&&token_valid(d.token));}
void drag_begin(UiTree *t,uint32_t n,UiPoint p){
    const auto *s=t->records[n].drag_source;
    if(!s||!s->enabled||!drag_source_valid(*s))return;
    t->drag={{ {t->records[n].entity,s->token},{},p,false},p,s->threshold};
}
bool drag_step(UiTree *t,ecs::EcsEntity hot,const UiInput &in,UiTreeRoute &route){
    auto &g=t->drag;auto &v=g.view;
    if(!v.source.entity.generation)return false;
    if(!source_live(t)){cancel_capture(t);return true;}
    const bool moved=in.mouse.x!=v.pointer.x||in.mouse.y!=v.pointer.y;
    v.pointer=in.mouse;
    const double dx=double(in.mouse.x)-g.anchor.x,dy=double(in.mouse.y)-g.anchor.y;
    const bool started=!v.dragging&&dx*dx+dy*dy>=double(g.threshold)*g.threshold;
    if(started){
        v.dragging=true;
        if(in.left_down&&!in.left_released)route.drag_started=v.source;
    }
    if(!v.dragging){if(in.left_released||!in.left_down)g={};return false;}
    const auto target=target_at(t,hot,in.mouse);
    if(in.wheel_y)v.target={};
    else if(in.left_down&&!in.left_released){
        // A newly rebound target under a stationary cursor must never become
        // a confirmed destination until the user actually moves again.
        if(started||moved||endpoint_equal(target,v.target))v.target=target;
        else v.target={};
    }else if(in.left_released&&!in.left_down&&target.entity.generation&&endpoint_equal(target,v.target))route.drop={v.source,target};
    if(in.left_released||!in.left_down)g={};
    return true;
}
void drag_layout(UiTree *t){
    auto &v=t->drag.view;if(!v.source.entity.generation)return;
    if(!source_live(t)){cancel_capture(t);return;}
    if(v.target.entity.generation&&!endpoint_equal(v.target,target_at(t,v.target.entity,v.pointer)))v.target={};
}
bool drag_preview(const UiTree *t,UiContext *ctx){
    const auto &v=t->drag.view;if(!v.dragging)return true;
    const auto *s=source_live(t);if(!s||!s->preview.texture||!detail::contains(t->viewport,v.pointer))return true;
    const auto &p=s->preview;
    const UiRect rect{v.pointer.x+s->preview_offset.x,v.pointer.y+s->preview_offset.y,p.intrinsic.x,p.intrinsic.y};
    if(!detail::rect_valid(rect)||!ui_push_clip(ctx,t->viewport))return false;
    const bool ok=ui_image(ctx,rect,p.uv,p.texture,p.tint);
    return ui_pop_clip(ctx)&&ok;
}
UiDragView drag_view(const UiTree *t){
    if(!current(t)||!source_live(t))return {};
    auto view=t->drag.view;
    if(view.target.entity.generation&&!endpoint_equal(view.target,target_at(t,view.target.entity,view.pointer)))view.target={};
    return view;
}
}
namespace veingine::ui {
UiDragView ui_tree_drag_view(const UiTree *t){return tree_detail::drag_view(t);}
}
