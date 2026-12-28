#include "tree_internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ui/draw.hpp"
#include <math.h>
namespace veingine::ui {
namespace {
using tree_detail::shown;using tree_detail::hit;using tree_detail::cancel_capture;
using tree_detail::focusable;using tree_detail::focused_index;using tree_detail::choose_focus;
uint32_t top_popup(const UiTree *t){
    if(!t->popup_count)return none;
    for(uint32_t i=t->count;i>0;--i){const uint32_t n=t->paint[i-1];const auto &r=t->records[n];
        if(r.popup&&r.popup->open&&shown(r)&&tree_detail::within(t,n,t->modal))return n;}
    return none;
}
void clear_interaction(Record &r){
    if(r.interaction)*r.interaction={};
    if(r.slider)r.slider->changed=false;
    if(r.checkbox)r.checkbox->changed=false;
    if(r.radio)r.radio->changed=false;
    if(r.radio_group)r.radio_group->changed=false;
    if(r.combo)r.combo->changed=false;
    if(r.text_field)r.text_field->changed=r.text_field->submitted=false;
}
void clear_interactions(UiTree *t){for(uint32_t i=0;i<t->count;++i)clear_interaction(t->records[i]);}
bool select_radio(UiTree *t,uint32_t n){
    auto &r=t->records[n];auto &group=*t->records[r.parent].radio_group;
    if(tree_detail::same(group.selected,r.entity))return false;
    group.selected=r.entity;group.changed=true;r.radio->changed=true;return true;
}
TreeStatus close_popup(UiTree *,uint32_t);
bool activate_choice(UiTree *t,uint32_t n,UiTreeRoute &route){
    auto &r=t->records[n];
    if(r.checkbox)r.checkbox->changed=detail::choice_toggle(r.checkbox->checked,true);
    else if(r.radio){
        const bool changed=select_radio(t,n);const auto trigger=tree_detail::combo_trigger(t,r.parent);
        if(trigger!=none){
            route.closed_popup=t->records[r.parent].entity;
            if(close_popup(t,r.parent)!=TREE_OK)return false;
            t->records[trigger].combo->changed=changed;
        }
    }else if(r.combo){
        route.opened_popup=r.combo->popup;
        if(ui_tree_popup_open(t,r.combo->popup)!=TREE_OK)return false;
    }
    return true;
}
void radio_move(UiTree *t,uint32_t n,bool backwards){
    const auto &r=t->records[n];const auto &parent=t->records[r.parent];
    uint32_t first=none,last=none,prior=none,next=none;bool seen=false;
    for(uint32_t i=parent.first;i!=none;i=t->records[i].next){
        if(!t->records[i].radio||!focusable(t,i))continue;
        if(first==none)first=i;
        if(i==n){seen=true;prior=last;}else if(seen&&next==none)next=i;
        last=i;
    }
    const auto chosen=backwards?(prior!=none?prior:last):(next!=none?next:first);
    if(chosen!=none){tree_detail::set_focus(t,t->records[chosen].entity);if(tree_detail::combo_trigger(t,r.parent)==none)select_radio(t,chosen);}
}
TreeStatus close_popup(UiTree *t,uint32_t n){
    if(n==none||!t->records[n].popup||!t->records[n].popup->open)return TREE_INVALID;
    tree_detail::tooltip_reset(t);
    auto &root=t->records[n];const auto restore=root.popup->return_focus;
    const uint32_t focus=focused_index(t);const bool owns_focus=tree_detail::within(t,focus,n);
    const uint32_t captured=t->active.generation?tree_detail::record_index(t,t->active):none;
    if(tree_detail::within(t,captured,n))cancel_capture(t);
    else if(t->drag.view.target.entity.generation&&tree_detail::within(t,tree_detail::record_index(t,t->drag.view.target.entity),n))t->drag.view.target={};
    for(uint32_t i=root.pre;i<root.subtree_end;++i){auto &r=t->records[t->preorder[i]];
        if(r.popup){r.popup->open=false;r.popup->return_focus={};}
        r.computed.visible=false;*r.published=r.computed;
        clear_interaction(r);
    }
    root.visible=false;
    if(owns_focus||root.popup->modal)tree_detail::set_focus(t,restore);
    tree_detail::refresh_paint(t);tree_detail::validate_focus(t);return TREE_OK;
}
}
void tree_detail::cancel_invalid_popups(UiTree *t){
    if(!t->popup_count)return;
    for(uint32_t i=0;i<t->count;++i){
        auto &r=t->records[i];
        if(!r.popup||!r.popup->open)continue;
        uint32_t n=r.parent;
        while(n!=none&&(!t->records[n].virtual_row||!t->records[n].virtual_row->changed))n=t->records[n].parent;
        if(n!=none){
            r.popup->return_focus={};close_popup(t,i);
        }else if(anchored_popup(r)&&!shown(r))close_popup(t,i);
    }
}
void tree_detail::cancel_invalid_combos(UiTree *t){
    for(uint32_t i=0;i<t->count;++i){
        auto &r=t->records[i];if(!r.combo)continue;
        const uint32_t group=record_index(t,r.combo->popup);
        auto &list=t->records[group];
        bool available=false;
        for(uint32_t n=list.first;n!=none&&!available;n=t->records[n].next){
            const auto &option=t->records[n];
            available=option.radio&&!option.disabled&&option.focus->enabled&&option.visible&&option.node->display!=Display::None;
        }
        // No selectable options means no trigger activation. This does not
        // change authored Disabled or a previously committed selection.
        const auto *visibility=static_cast<const Visibility *>(ecs::ecs_get_const(t->world,list.entity,t->ids.visibility));
        r.disabled=r.disabled||!available||!r.focus->enabled||list.node->display==Display::None||(visibility&&!visibility->visible)||
            (anchored_popup(list)&&!list.computed.laid_out);
        if(!list.popup->open)continue;
        const auto bounds=detail::intersection(r.computed.rect,r.computed.clip);
        bool has_option=false;
        for(uint32_t n=list.first;n!=none&&!has_option;n=t->records[n].next)
            has_option=t->records[n].radio&&focusable(t,n);
        if(!shown(r)||r.disabled||!r.focus->enabled||bounds.width<=0||bounds.height<=0||!has_option)close_popup(t,group);
    }
}
TreeStatus ui_tree_popup_open(UiTree *t,ecs::EcsEntity e){
    if(!tree_detail::current(t))return TREE_STALE;
    const uint32_t n=tree_detail::record_index(t,e);if(n==none)return TREE_INVALID;
    auto &r=t->records[n];if(!r.popup||r.popup->open||r.node->display==Display::None||
       (r.parent!=none&&!shown(t->records[r.parent]))||!tree_detail::within(t,n,t->modal))return TREE_INVALID;
    if(tree_detail::anchored_popup(r)&&!r.computed.laid_out)return TREE_INVALID;
    if(const auto *visibility=static_cast<const Visibility *>(ecs::ecs_get_const(t->world,e,t->ids.visibility));visibility&&!visibility->visible)return TREE_INVALID;
    tree_detail::tooltip_reset(t);
    r.popup->return_focus=ui_tree_focused(t);r.popup->open=true;
    if(r.popup->modal){tree_detail::set_focus(t,{});cancel_capture(t);}
    else if(t->drag.view.source.entity.generation||t->scrollbar_drag.target.generation)cancel_capture(t);
    t->valid=false;return TREE_OK;
}
TreeStatus ui_tree_popup_close(UiTree *t,ecs::EcsEntity e){return tree_detail::current(t)?close_popup(t,tree_detail::record_index(t,e)):TREE_STALE;}
TreeStatus ui_tree_interact(UiTree *t,const UiInput &raw,UiTreeRoute *route){
    auto input=raw;
    UiTreeRoute result{};result.pointer_consumed=result.wheel_consumed=result.keyboard_consumed=true;
    if(route)*route=result;
    if(!tree_detail::current(t)){if(t&&(t->drag.view.source.entity.generation||t->scrollbar_drag.target.generation))cancel_capture(t);return TREE_STALE;}
    if(!isfinite(input.mouse.x)||!isfinite(input.mouse.y)||!isfinite(input.wheel_y)||(input.text_bytes&&!input.text)){
        if(t->drag.view.source.entity.generation||t->scrollbar_drag.target.generation)cancel_capture(t);
        return TREE_INVALID;
    }
    t->pointer_down=input.left_down;
    clear_interactions(t);tree_detail::validate_focus(t);const auto previous_focus=t->focused;
    const auto current_focus=tree_detail::focused_index(t);
    // A click on a different control cannot act on the old committed value
    // while the field visibly shows a replacement. Consume the entire first
    // gesture to cancel composition; a click within the field still edits.
    if(t->preedit.length&&input.left_pressed&&
       (current_focus==none||!hit(t->records[current_focus],input.mouse))){
        cancel_capture(t);t->suppress_pointer=true;
    }
    detail::preedit_route(t->preedit,input,current_focus!=none&&t->records[current_focus].text_field);
    const uint32_t top=top_popup(t);
    const bool escape=(input.keys_pressed&UI_ESCAPE)!=0;
    if((escape&&t->drag.view.source.entity.generation)||((escape||!input.pointer_available)&&t->scrollbar_drag.target.generation)){
        cancel_capture(t);tree_detail::tooltip_reset(t);
        result.focused=t->focused;
        if(input.left_released||!input.left_down)t->suppress_pointer=false;
        if(route)*route=result;
        return TREE_OK;
    }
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
    uint32_t hover_hint=none;bool tooltip_blocked=false;
    ecs::EcsEntity hot{};bool active_present=false,disabled_hot=false;ScrollPosition *wheel=nullptr;float wheel_max=0;bool wheel_x=false;uint32_t wheel_node=none;
    for(uint32_t i=t->count;i>0;--i){const uint32_t n=t->paint[i-1];auto &r=t->records[n];
        if(!shown(r)||!tree_detail::within(t,n,t->modal))continue;
        auto *interaction=r.interaction;
        if(interaction&&!r.disabled&&tree_detail::same(r.entity,t->active))active_present=true;
        if(t->suppress_pointer||(layer!=none&&r.scope!=layer)||!hit(r,input.mouse))continue;
        if(!tooltip_blocked&&(interaction||r.tooltip)){
            tooltip_blocked=true;if(r.tooltip&&(!r.disabled||r.tooltip->show_disabled))hover_hint=n;
        }
        if(interaction&&!hot.generation&&!disabled_hot){
            if(r.disabled)disabled_hot=true;
            else hot=r.entity;
        }
        if(!wheel&&input.wheel_y&&t->config.scroll_step>0){
            auto *scroll=r.scroll;
            if(scroll&&(r.computed.max_scroll.y>0||r.computed.max_scroll.x>0)){
                wheel=scroll;wheel_node=n;wheel_x=r.computed.max_scroll.y<=0;wheel_max=wheel_x?r.computed.max_scroll.x:r.computed.max_scroll.y;}
            else if(r.scrollbar&&!r.disabled){
                UiAxis axis{};const auto target=tree_detail::scrollbar_target(t,r,&axis);
                if(target!=none){auto &dst=t->records[target];wheel=dst.scroll;wheel_node=target;
                    wheel_x=axis==UI_HORIZONTAL;wheel_max=wheel_x?dst.computed.max_scroll.x:dst.computed.max_scroll.y;}
            }
        }
    }
    if(t->active.generation&&!active_present)cancel_capture(t);
    // Blank popup chrome owns the entire pointer gesture as well as controls.
    if(input.left_pressed&&((layer!=none&&!hot.generation)||disabled_hot))t->suppress_pointer=true;
    if(t->suppress_pointer){hot={};wheel=nullptr;wheel_node=none;}
    if((top!=none&&(hover_hint==none||!tree_detail::within(t,hover_hint,top)))||t->suppress_pointer||t->active.generation||input.left_down||input.left_pressed||input.left_released||
       input.wheel_y||(input.keys_pressed&~UI_SHIFT)||input.text_bytes||!input.pointer_available)tree_detail::tooltip_reset(t);
    else tree_detail::tooltip_update(t,hover_hint,input);
    const bool press=input.left_pressed&&!t->active.generation&&hot.generation&&!t->suppress_pointer&&
        (input.pointer_available||!t->records[tree_detail::record_index(t,hot)].scrollbar);
    if(press){t->active=hot;const auto n=tree_detail::record_index(t,hot);
        if(focusable(t,n))tree_detail::set_focus(t,hot);
        tree_detail::drag_begin(t,n,input.mouse);
    }
    if(input.left_pressed&&!modal&&layer==none&&!t->suppress_pointer&&(!hot.generation||!focusable(t,tree_detail::record_index(t,hot))))tree_detail::set_focus(t,{});
    if(hot.generation)t->records[tree_detail::record_index(t,hot)].interaction->hovered=true;
    const bool drag_owned=tree_detail::drag_step(t,hot,input,result);
    uint32_t pointer_slider=none,pointer_field=none,pointer_choice=none,activate=none;
    bool scrollbar_owned=false,scrollbar_changed=false;
    if(t->active.generation&&!drag_owned){const uint32_t n=tree_detail::record_index(t,t->active);auto &r=t->records[n];
        if(auto *state=r.interaction){
            state->pressed=press;state->held=input.left_down;state->released=input.left_released;
            state->clicked=input.left_released&&tree_detail::same(hot,t->active);
        }
        if(r.slider&&(press||input.left_down||input.left_released)){
            if(!tree_detail::slider_input(t,r,input,true))return TREE_INVALID;
            pointer_slider=n;
        }
        if(r.scrollbar&&(press||input.left_down||input.left_released)){
            scrollbar_owned=true;
            if(!tree_detail::scrollbar_input(t,r,input,true,press,&scrollbar_changed))return TREE_INVALID;
            // A scroll gesture owns the pointer, not a generic button click.
            r.interaction->clicked=false;
        }
        if(r.text_field&&(press||input.left_down||input.left_released))pointer_field=n;
        if(r.checkbox||r.radio||r.combo){
            pointer_choice=n;
            if(r.interaction->clicked)activate=n;
        }
    }
    result.pointer_consumed=scrollbar_owned||drag_owned||modal||layer!=none||hot.generation||disabled_hot||t->active.generation||t->suppress_pointer;
    result.wheel_consumed=scrollbar_owned||drag_owned||modal||layer!=none||wheel||t->suppress_pointer;
    if(input.left_released||!input.left_down){t->active={};t->drag={};t->scrollbar_drag={};t->suppress_pointer=false;}
    if(scrollbar_owned){
        if(scrollbar_changed){t->valid=false;result.layout_required=true;}
        result.focused=t->focused;result.keyboard_consumed=true;
        if(route)*route=result;
        return TREE_OK;
    }
    if(activate!=none){
        if(!activate_choice(t,activate,result))return TREE_INVALID;
        if(result.opened_popup.generation||result.closed_popup.generation){
            result.focused=t->focused;result.keyboard_consumed=true;result.layout_required=result.opened_popup.generation!=0;
            if(route)*route=result;
            return TREE_OK;
        }
    }
    if(wheel){float &offset=wheel_x?wheel->x:wheel->y;const double current=fmin(wheel_max,fmax(0,offset));
        const float next=float(fmin(wheel_max,fmax(0,current-double(input.wheel_y)*t->config.scroll_step)));
        if(offset!=next&&wheel_node!=none&&(t->records[wheel_node].virtual_list||t->records[wheel_node].scroll_bound||drag_owned)){
            offset=next;t->valid=false;result.layout_required=true;result.focused=t->focused;
            if(route)*route=result;
            return TREE_OK;
        }
        offset=next;
    }
    if(drag_owned){
        result.focused=t->focused;result.keyboard_consumed=true;
        if(route)*route=result;
        return TREE_OK;
    }
    const bool tab=(input.keys_pressed&UI_TAB)!=0;
    if(tab&&choose_focus(t,(input.keys_pressed&UI_SHIFT)!=0,
                         route&&!input.left_down&&!input.left_pressed&&!input.left_released&&!input.wheel_y)){
        result.focused=t->focused;result.keyboard_consumed=true;result.layout_required=true;
        *route=result;return TREE_OK;
    }
    result.focused=t->focused;
    result.keyboard_consumed=modal||t->focused.generation;
    const uint32_t n=focused_index(t);
    const bool keys_allowed=!tab&&!(escape&&modal);
    if(pointer_field!=none&&pointer_field==n){
        auto &r=t->records[n];
        if(!tree_detail::text_field_input(t,r,input,tree_detail::same(previous_focus,r.entity),true,keys_allowed,&result.clipboard,&result.history))return TREE_INVALID;
    }
    if(keys_allowed){
        if(n!=none&&t->records[n].slider){
            // One reducer per gesture: captured pointer wins over keyboard
            // on the same slider; Tab and modal Escape already consumed.
            if(n!=pointer_slider&&!tree_detail::slider_input(t,t->records[n],input,false))return TREE_INVALID;
        }else if(n!=none&&t->records[n].scrollbar){
            bool changed=false;
            if(!tree_detail::scrollbar_input(t,t->records[n],input,false,false,&changed))return TREE_INVALID;
            if(changed){t->valid=false;result.layout_required=true;}
        }else if(n!=none&&t->records[n].text_field){
            auto &r=t->records[n];
            if(n!=pointer_field&&!tree_detail::text_field_input(t,r,input,tree_detail::same(previous_focus,r.entity),false,true,&result.clipboard,&result.history))return TREE_INVALID;
        }else if(n!=none&&(t->records[n].checkbox||t->records[n].radio||t->records[n].combo)){
            if(pointer_choice==none){
                if(t->records[n].radio&&(input.keys_pressed&(UI_LEFT|UI_UP|UI_RIGHT|UI_DOWN)))
                    radio_move(t,n,(input.keys_pressed&(UI_LEFT|UI_UP))!=0);
                else if((input.keys_pressed&(UI_ENTER|UI_SPACE))||(t->records[n].combo&&(input.keys_pressed&(UI_UP|UI_DOWN)))){
                    if(!activate_choice(t,n,result))return TREE_INVALID;
                }
            }
            result.focused=t->focused;result.layout_required=result.opened_popup.generation!=0;
        }else if(n!=none&&t->records[n].virtual_row&&((input.keys_pressed&(UI_UP|UI_DOWN|UI_HOME|UI_END))||
                   (t->records[t->records[n].parent].virtual_list->columns>1&&(input.keys_pressed&(UI_LEFT|UI_RIGHT))))){
            auto &row=t->records[n];const auto &list=t->records[row.parent];const auto item=row.virtual_item;
            const auto count=list.virtual_list->item_count,columns=list.virtual_list->columns;
            uint32_t target=item;
            if(input.keys_pressed&UI_HOME)target=0;
            else if(input.keys_pressed&UI_END)target=count-1;
            else if((input.keys_pressed&UI_UP)&&item>=columns)target=item-columns;
            else if((input.keys_pressed&UI_DOWN)&&uint64_t(item)+columns<count)target=item+columns;
            else if(columns>1&&(input.keys_pressed&UI_LEFT)&&item%columns)target=item-1;
            else if(columns>1&&(input.keys_pressed&UI_RIGHT)&&item%columns+1<columns&&item+1<count)target=item+1;
            if(target!=item){
                const bool backwards=(input.keys_pressed&(UI_UP|UI_END|UI_LEFT))!=0;
                uint32_t first=none,last=0,chosen=none;
                for(uint32_t i=list.first;i!=none;i=t->records[i].next){
                    const auto value=t->records[i].virtual_item;if(value==none)continue;
                    if(first==none)first=value;
                    last=value;
                    if(focusable(t,i)&&(backwards?value<=target:value>=target)){
                        if(chosen==none||backwards)chosen=i;
                    }
                }
                bool seek=first==none||target<first||target>last;
                if(!seek&&chosen!=none)tree_detail::set_focus(t,t->records[chosen].entity);
                else if(!seek&&backwards&&first){target=first-1;seek=true;}
                else if(!seek&&!backwards&&last+1<count){target=last+1;seek=true;}
                if(seek){
                    if(!tree_detail::virtual_list_seek(t,row,target))return TREE_INVALID;
                    result.layout_required=true;
                }
            }
            result.focused=t->focused;
        }else if(n!=none&&t->records[n].focus->activate_on_keys&&(input.keys_pressed&(UI_ENTER|UI_SPACE))){
            // An activation is a semantic click, not a synthetic mouse event.
            // A simultaneous pointer gesture keeps ownership of this event.
            if(!input.left_down&&!input.left_pressed&&!input.left_released&&!t->active.generation)
                t->records[n].interaction->clicked=true;
        }else result.keyboard_target=t->focused;
    }
    if(route)*route=result;
    return TREE_OK;
}
TreeStatus ui_tree_draw(UiTree *t, ui::UiContext *ctx) {
    if (!ctx)
        return TREE_INVALID;
    if (!tree_detail::current(t)) {
        if(t&&(t->drag.view.source.entity.generation||t->scrollbar_drag.target.generation))cancel_capture(t);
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
        if(ok)
            if(const auto *frame=static_cast<const Frame *>(ecs::ecs_get_const(t->world,r.entity,t->ids.frame)))
                ok=ui_frame(ctx,n.rect,*frame);
        if(ok&&(r.checkbox||r.radio))ok=tree_detail::choice_draw(t,r,ctx);
        if(ok&&r.combo)ok=tree_detail::combo_draw(t,r,ctx);
        if (ok&&r.slider)
            ok=tree_detail::slider_draw(t,r,ctx);
        if(ok&&r.scrollbar)ok=tree_detail::scrollbar_draw(t,r,ctx);
        if (ok&&r.text_field)
            ok=tree_detail::text_field_draw(t,r,ctx);
        if (ok&&!(r.radio&&tree_detail::combo_trigger(t,r.parent)!=none))
            if (auto *text = static_cast<const Text *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text))) {
                auto *font =
                    static_cast<const TextFont *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_font));
                auto *color =
                    static_cast<const TextColor *>(ecs::ecs_get_const(t->world, r.entity, t->ids.text_color));
                auto *layout = static_cast<const TextLayout *>(
                    ecs::ecs_get_const(t->world, r.entity, t->ids.text_layout));
                float scale{};
                if (!tree_detail::text_scale(font, &scale) || (layout && (layout->align > TextAlign::Right ||
                        (layout->ellipsize&&layout->wrap_words))))
                    ok = false;
                else if(layout&&layout->wrap_words){
                    detail::WrapBudget budget{};
                    ok=detail::wrap_budget(*font->font,scale,n.content.width,n.content.height,&budget);
                    if(ok&&budget.lines){
                        auto box=n.content;
                        if(layout->vertical_center){
                            detail::WrappedMetrics metrics{};
                            ok=detail::wrapped_lines(*font->font,text->bytes,text->length,budget.width,budget.lines,&metrics);
                            if(ok){
                                const float offset=float(fmax(0.,double(box.height)-double(metrics.lines)*budget.line_height)*.5);
                                box.y+=offset;box.height-=offset;
                            }
                        }
                        if(ok)ok=ui_push_clip(ctx,n.content);
                        if(ok){
                            ok=detail::draw_wrapped_lines(ctx,*font->font,box,text->bytes,text->length,
                                color?color->color:ctx->config.style.text,scale,budget,layout->align);
                            const bool popped=ui_pop_clip(ctx);ok=ok&&popped;
                        }
                    }
                }else {
                    ui::UiPoint pos{n.content.x, n.content.y};UiTextFit fit{};
                    const bool fitted=layout&&layout->ellipsize;
                    if(fitted&&!ui_fit_text_line(*font->font,text->bytes,text->length,fmaxf(0,n.content.width/scale),&fit))ok=false;
                    if (layout && (layout->align != TextAlign::Left || layout->vertical_center)) {
                        auto measured = fitted?UiPoint{fit.width,font->font->line_height}:ui::ui_measure_text(*font->font,text->bytes,text->length);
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
                    // Overflow applies to a node's own text as well as its
                    // children. Otherwise a clipped label overlaps siblings.
                    const bool clip_text=fitted||r.node->overflow_x!=Overflow::Visible||r.node->overflow_y!=Overflow::Visible;
                    const auto ink=color?color->color:ctx->config.style.text;
                    auto draw_text=[&](){return fitted?ui_text_fitted(ctx,*font->font,pos,text->bytes,text->length,ink,scale,fit):
                        ui_text_scaled(ctx,*font->font,pos,text->bytes,text->length,ink,scale);};
                    if(ok&&clip_text){
                        auto clip=n.clip;const auto own=detail::intersection(n.clip,n.content);
                        if(fitted||r.node->overflow_x!=Overflow::Visible){clip.x=own.x;clip.width=own.width;}
                        if(r.node->overflow_y!=Overflow::Visible){clip.y=own.y;clip.height=own.height;}
                        ok=ui::ui_push_clip(ctx,clip);
                        if(ok){ok=draw_text();const bool popped=ui::ui_pop_clip(ctx);ok=ok&&popped;}
                    }else if(ok)ok=draw_text();
                }
            }
        bool popped = ui::ui_pop_clip(ctx);
        if (!ok || !popped) {
            detail::fail(ctx, UI_INVALID);
            return TREE_DRAW_ERROR;
        }
    }
    if(!tree_detail::drag_preview(t,ctx)||!tree_detail::tooltip_draw(t,ctx)){detail::fail(ctx,UI_INVALID);return TREE_DRAW_ERROR;}
    return TREE_OK;
}
} // namespace veingine::ui
