#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ui/draw.hpp"
#include <math.h>
namespace veingine::ui {
namespace {
bool shown(const Record &r){return r.computed.laid_out&&r.computed.visible;}
bool hit(const Record &r,UiPoint point){return shown(r)&&detail::contains(detail::intersection(r.computed.rect,r.computed.clip),point);}
bool focusable(const UiTree *t,uint32_t n){
    if(n==none||!shown(t->records[n])||!t->records[n].focus||!t->records[n].focus->enabled||!tree_detail::within(t,n,t->modal))return false;
    const auto visible=detail::intersection(t->records[n].computed.rect,t->records[n].computed.clip);return visible.width>0&&visible.height>0;
}
uint32_t focused_index(const UiTree *t){return t->focused.generation?tree_detail::record_index(t,t->focused):none;}
void choose_focus(UiTree *t,bool backwards){
    const uint32_t previous=focused_index(t);uint32_t first=none,last=none,next=none,prior=none;bool seen=false;
    for(uint32_t i=0;i<t->count;++i){const uint32_t n=t->paint[i];if(!focusable(t,n))continue;
        if(first==none)first=n;
        if(n==previous){prior=last;seen=true;}else if(seen&&next==none)next=n;
        last=n;
    }
    const uint32_t n=backwards?(prior!=none?prior:last):(next!=none?next:first);
    t->focused=n==none?ecs::EcsEntity{}:t->records[n].entity;
}
uint32_t top_popup(const UiTree *t){
    if(!t->popup_count)return none;
    for(uint32_t i=t->count;i>0;--i){const uint32_t n=t->paint[i-1];const auto &r=t->records[n];
        if(r.popup&&r.popup->open&&shown(r)&&tree_detail::within(t,n,t->modal))return n;}
    return none;
}
void clear_interactions(UiTree *t){for(uint32_t i=0;i<t->count;++i)if(auto *state=t->records[i].interaction)*state={};}
void cancel_capture(UiTree *t){if(t->pointer_down||t->active.generation)t->suppress_pointer=true;t->active={};}
TreeStatus close_popup(UiTree *t,uint32_t n){
    if(n==none||!t->records[n].popup||!t->records[n].popup->open)return TREE_INVALID;
    auto &root=t->records[n];const auto restore=root.popup->return_focus;
    const uint32_t focus=focused_index(t);const bool owns_focus=tree_detail::within(t,focus,n);
    const uint32_t captured=t->active.generation?tree_detail::record_index(t,t->active):none;
    if(tree_detail::within(t,captured,n))cancel_capture(t);
    for(uint32_t i=root.pre;i<root.subtree_end;++i){auto &r=t->records[t->preorder[i]];
        if(r.popup){r.popup->open=false;r.popup->return_focus={};}
        r.computed.visible=false;*r.published=r.computed;
        if(r.interaction)*r.interaction={};
    }
    root.visible=false;
    if(owns_focus||root.popup->modal)t->focused=restore;
    tree_detail::refresh_paint(t);tree_detail::validate_focus(t);return TREE_OK;
}
}
void tree_detail::validate_focus(UiTree *t){
    if(!focusable(t,focused_index(t)))t->focused={};
    if(!t->focused.generation&&t->modal!=none)choose_focus(t,false);
}
TreeStatus ui_tree_focus(UiTree *t,ecs::EcsEntity e){
    if(!tree_detail::current(t))return TREE_STALE;
    if(!e.generation){t->focused={};return TREE_OK;}
    if(!focusable(t,tree_detail::record_index(t,e)))return TREE_INVALID;
    t->focused=e;return TREE_OK;
}
ecs::EcsEntity ui_tree_focused(const UiTree *t){return tree_detail::current(t)&&focusable(t,focused_index(t))?t->focused:ecs::EcsEntity{};}
TreeStatus ui_tree_popup_open(UiTree *t,ecs::EcsEntity e){
    if(!tree_detail::current(t))return TREE_STALE;
    const uint32_t n=tree_detail::record_index(t,e);if(n==none)return TREE_INVALID;
    auto &r=t->records[n];if(!r.popup||r.popup->open||r.node->display==Display::None||
       (r.parent!=none&&!shown(t->records[r.parent]))||!tree_detail::within(t,n,t->modal))return TREE_INVALID;
    if(const auto *visibility=static_cast<const Visibility *>(ecs::ecs_get_const(t->world,e,t->ids.visibility));visibility&&!visibility->visible)return TREE_INVALID;
    r.popup->return_focus=ui_tree_focused(t);r.popup->open=true;
    if(r.popup->modal){t->focused={};cancel_capture(t);}
    t->valid=false;return TREE_OK;
}
TreeStatus ui_tree_popup_close(UiTree *t,ecs::EcsEntity e){return tree_detail::current(t)?close_popup(t,tree_detail::record_index(t,e)):TREE_STALE;}
TreeStatus ui_tree_interact(UiTree *t,const UiInput &input,UiTreeRoute *route){
    UiTreeRoute result{};result.pointer_consumed=result.wheel_consumed=result.keyboard_consumed=true;
    if(route)*route=result;
    if(!tree_detail::current(t))return TREE_STALE;
    if(!isfinite(input.mouse.x)||!isfinite(input.mouse.y)||!isfinite(input.wheel_y))return TREE_INVALID;
    t->pointer_down=input.left_down;
    clear_interactions(t);tree_detail::validate_focus(t);
    const uint32_t top=top_popup(t);
    const bool escape=(input.keys_pressed&UI_ESCAPE)!=0;
    bool inside=false;
    if(top!=none)for(uint32_t i=t->records[top].pre;i<t->records[top].subtree_end&&!inside;++i)inside=hit(t->records[t->preorder[i]],input.mouse);
    if(top!=none&&((escape&&t->records[top].popup->dismiss_escape)||(input.left_pressed&&!t->suppress_pointer&&!inside&&t->records[top].popup->dismiss_outside))){
        result.closed_popup=t->records[top].entity;
        if(input.left_pressed||input.left_down)t->suppress_pointer=true;
        close_popup(t,top);result.focused=t->focused;
        if(input.left_released||!input.left_down)t->suppress_pointer=false;
        if(route)*route=result;
        return TREE_OK;
    }
    const bool modal=t->modal!=none;uint32_t layer=none;
    for(uint32_t i=t->popup_count?t->count:0;i>0;--i){const uint32_t n=t->paint[i-1];const auto &r=t->records[n];
        if(r.scope!=none&&tree_detail::within(t,n,t->modal)&&hit(r,input.mouse)){layer=r.scope;break;}}
    ecs::EcsEntity hot{};bool active_present=false;ScrollPosition *wheel=nullptr;float wheel_max=0;bool wheel_x=false;
    for(uint32_t i=t->count;i>0;--i){const uint32_t n=t->paint[i-1];auto &r=t->records[n];
        if(!shown(r)||!tree_detail::within(t,n,t->modal))continue;
        auto *interaction=r.interaction;
        if(interaction&&tree_detail::same(r.entity,t->active))active_present=true;
        if(t->suppress_pointer||(layer!=none&&r.scope!=layer)||!hit(r,input.mouse))continue;
        if(interaction&&!hot.generation)hot=r.entity;
        if(!wheel&&input.wheel_y&&t->config.scroll_step>0){
            auto *scroll=r.scroll;
            if(scroll&&(r.computed.max_scroll.y>0||r.computed.max_scroll.x>0)){
                wheel=scroll;wheel_x=r.computed.max_scroll.y<=0;wheel_max=wheel_x?r.computed.max_scroll.x:r.computed.max_scroll.y;}
        }
    }
    if(t->active.generation&&!active_present)cancel_capture(t);
    // Blank popup chrome owns the entire pointer gesture as well as controls.
    if(input.left_pressed&&layer!=none&&!hot.generation)t->suppress_pointer=true;
    if(t->suppress_pointer){hot={};wheel=nullptr;}
    const bool press=input.left_pressed&&!t->active.generation&&hot.generation&&!t->suppress_pointer;
    if(press){t->active=hot;if(focusable(t,tree_detail::record_index(t,hot)))t->focused=hot;}
    if(input.left_pressed&&!modal&&layer==none&&!t->suppress_pointer&&(!hot.generation||!focusable(t,tree_detail::record_index(t,hot))))t->focused={};
    if(hot.generation)t->records[tree_detail::record_index(t,hot)].interaction->hovered=true;
    if(t->active.generation){if(auto *state=t->records[tree_detail::record_index(t,t->active)].interaction){
        state->pressed=press;state->held=input.left_down;state->released=input.left_released;
        state->clicked=input.left_released&&tree_detail::same(hot,t->active);}}
    result.pointer_consumed=modal||layer!=none||hot.generation||t->active.generation||t->suppress_pointer;
    result.wheel_consumed=modal||layer!=none||wheel||t->suppress_pointer;
    if(input.left_released||!input.left_down){t->active={};t->suppress_pointer=false;}
    if(wheel){float &offset=wheel_x?wheel->x:wheel->y;const double current=fmin(wheel_max,fmax(0,offset));
        offset=float(fmin(wheel_max,fmax(0,current-double(input.wheel_y)*t->config.scroll_step)));}
    const bool tab=(input.keys_pressed&UI_TAB)!=0;
    if(tab)choose_focus(t,(input.keys_pressed&UI_SHIFT)!=0);
    result.focused=t->focused;
    result.keyboard_consumed=modal||t->focused.generation;
    if(!tab&&!(escape&&modal))result.keyboard_target=t->focused;
    if(route)*route=result;
    return TREE_OK;
}
TreeStatus ui_tree_draw(UiTree *t, ui::UiContext *ctx) {
    if (!ctx)
        return TREE_INVALID;
    if (!tree_detail::current(t)) {
        detail::fail(ctx, UI_INVALID);
        return TREE_STALE;
    }
    if (!detail::active_frame(ctx))
        return TREE_INVALID;
    for (uint32_t i = 0; i < t->count; ++i) {
        const auto &r = t->records[t->paint[i]];
        const auto &n = r.computed;
        if (!n.visible || !n.laid_out || n.clip.width <= 0 || n.clip.height <= 0)
            continue;
        auto visible = detail::intersection(n.rect, n.clip);
        if (visible.width <= 0 || visible.height <= 0)
            continue;
        if (!ui::ui_push_clip(ctx, n.clip))
            return TREE_DRAW_ERROR;
        const auto *bg =
            static_cast<const BackgroundColor *>(ecs::ecs_get_const(t->world, r.entity, t->ids.background));
        const auto *border =
            static_cast<const BorderColor *>(ecs::ecs_get_const(t->world, r.entity, t->ids.border));
        bool ok = true;
        if (bg || border) {
            const auto *radius =
                static_cast<const BorderRadius *>(ecs::ecs_get_const(t->world, r.entity, t->ids.radius));
            float pw = r.parent == none ? t->viewport.width : t->records[r.parent].computed.content.width;
            auto b = r.node->border;
            ui::UiEdgeWidths widths{
                tree_detail::length(t, b.top, pw, 0), tree_detail::length(t, b.right, pw, 0),
                tree_detail::length(t, b.bottom, pw, 0), tree_detail::length(t, b.left, pw, 0)};
            ok = ui::ui_box(ctx, n.rect, bg ? bg->color : ui::UiColor{},
                            border ? border->color : ui::UiColor{}, widths,
                            radius ? radius->corners : ui::UiCorners{});
        }
        if (ok)
            if (auto *im =
                    static_cast<const ImageNode *>(ecs::ecs_get_const(t->world, r.entity, t->ids.image)))
                ok = ui::ui_image(ctx, n.content, im->uv, im->texture, im->tint);
        if (ok)
            if (auto *text = static_cast<const Text *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text))) {
                auto *font =
                    static_cast<const TextFont *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_font));
                auto *color =
                    static_cast<const TextColor *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_color));
                auto *layout = static_cast<const TextLayout *>(
                    ecs::ecs_get_const(t->world, r.entity, t->ids.text_layout));
                float scale{};
                if (!tree_detail::text_scale(font, &scale) || (layout && layout->align > TextAlign::Right))
                    ok = false;
                else {
                    ui::UiPoint pos{n.content.x, n.content.y};
                    if (layout && (layout->align != TextAlign::Left || layout->vertical_center)) {
                        auto measured = ui::ui_measure_text(*font->font, text->bytes, text->length);
                        measured.x *= scale;
                        measured.y *= scale;
                        float spare = fmaxf(0, n.content.width - measured.x);
                        if (layout->align == TextAlign::Center)
                            pos.x += spare * .5f;
                        else if (layout->align == TextAlign::Right)
                            pos.x += spare;
                        if (layout->vertical_center)
                            pos.y += fmaxf(0, (n.content.height - measured.y) * .5f);
                    }
                    ok = ui::ui_text_scaled(ctx, *font->font, pos, text->bytes, text->length,
                                            color ? color->color : ctx->config.style.text, scale);
                }
            }
        bool popped = ui::ui_pop_clip(ctx);
        if (!ok || !popped) {
            detail::fail(ctx, UI_INVALID);
            return TREE_DRAW_ERROR;
        }
    }
    return TREE_OK;
}
} // namespace veingine::ui
