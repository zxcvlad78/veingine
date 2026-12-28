#include "veingine/ui/widgets.hpp"
#include "internal.hpp"
#include <math.h>
#include <string.h>

namespace veingine::ui {
static UiRect inset(UiRect r, float p) {
    float x = fminf(p, r.width * .5f), y = fminf(p, r.height * .5f);
    return {r.x + x, r.y + y, r.width - 2 * x, r.height - 2 * y};
}
static void caption(UiContext *c, UiRect r, const UiFont &font, const char *label, bool centered) {
    if (!detail::active_frame(c) || !label)
        return;
    if (!detail::rect_valid(r)) {
        detail::fail(c, UI_INVALID);
        return;
    }
    auto visible = detail::intersection(r, c->clips[c->clip_count - 1]);
    if (visible.width <= 0 || visible.height <= 0 || !ui_push_clip(c, r))
        return;
    const auto bytes = strlen(label);
    UiPoint size = ui_measure_text(font, label, bytes);
    const float x = centered ? r.x + fmaxf(0, (r.width - size.x) * .5f) : r.x;
    const float y = r.y + fmaxf(0, (r.height - size.y) * .5f);
    ui_text(c, font, {x, y}, label, bytes, c->config.style.text);
    ui_pop_clip(c);
}
void ui_panel(UiContext *c, UiRect r) {
    if (detail::active_frame(c)) {
        ui_fill(c, r, c->config.style.panel);
        ui_border(c, r, c->config.style.border_width, c->config.style.border);
    }
}
void ui_label(UiContext *c, UiRect r, const UiFont &font, const char *text) {
    if (!detail::active_frame(c))
        return;
    caption(c, r, font, text, false);
}
bool ui_button(UiContext *c, UiId id, UiRect r, const UiFont &font, const char *label) {
    if (!detail::active_frame(c))
        return false;
    bool clicked = detail::interact(c, id, r);
    if (!detail::active_frame(c))
        return false;
    ui_fill(c, r, detail::control_color(c, id));
    ui_border(c, r, c->config.style.border_width, c->config.style.border);
    // Horizontal padding is independent of vertical clipping: short buttons still
    // center their glyphs within the border rather than clipping the baseline.
    float px = fminf(c->config.style.padding, r.width * .5f),
          py = fminf(c->config.style.border_width, r.height * .5f);
    caption(c, {r.x + px, r.y + py, r.width - 2 * px, r.height - 2 * py}, font, label, true);
    return clicked;
}
bool ui_checkbox(UiContext *c, UiId id, UiRect r, const UiFont &font, const char *label, bool *value) {
    if (!detail::active_frame(c))
        return false;
    if (!value)
        return detail::fail(c, UI_INVALID);
    bool clicked = detail::interact(c, id, r);
    if (!detail::active_frame(c))
        return false;
    const bool changed=detail::choice_toggle(*value,clicked);
    const UiStyle &s = c->config.style;
    UiRect inner = inset(r, s.padding);
    float edge = fminf(inner.height, inner.width);
    UiRect box{inner.x, inner.y + (inner.height - edge) * .5f, edge, edge};
    detail::choice_mark(c,box,*value,false,detail::control_color(c,id),s.border,s.accent,s.border_width);
    float label_x = fminf(inner.x + inner.width, box.x + box.width + s.spacing);
    caption(c, {label_x, inner.y, inner.x + inner.width - label_x, inner.height}, font, label, false);
    return changed;
}
bool ui_slider(UiContext *c, UiId id, UiRect r, float min, float max, float *value) {
    if (!detail::active_frame(c))
        return false;
    if (!value || !isfinite(min) || !isfinite(max) || max <= min || !isfinite(*value))
        return detail::fail(c, UI_INVALID);
    detail::interact(c, id, r);
    if (!detail::active_frame(c))
        return false;
    const UiStyle &s = c->config.style;
    float old = *value;
    *value = fminf(max, fmaxf(min, *value));
    if (c->active == id && r.width > 0 &&
        (c->input.left_down || c->input.left_pressed || c->input.left_released)) {
        double t = fmin(1, fmax(0, (double(c->input.mouse.x) - r.x) / r.width));
        *value = float(double(min) + (double(max) - min) * t);
    }
    float ratio = float((double(*value) - min) / (double(max) - min));
    ui_fill(c, r, detail::control_color(c, id));
    ui_fill(c, {r.x, r.y, r.width * ratio, r.height}, s.accent);
    ui_border(c, r, s.border_width, s.border);
    return old != *value;
}
UiStatus ui_text_focus(UiContext *c,UiId id,bool move_to_end){
    if(!c)return UI_INVALID;
    if(c->in_frame)return UI_FRAME_STATE;
    if(c->focus!=id||move_to_end){c->focus=id;c->edit={};c->active=0;c->text_area_valid=false;detail::preedit_clear(c->preedit);}
    return UI_OK;
}
static UiEditResult edit_text(UiContext *c,UiId id,UiRect r,const UiFont &font,char *buffer,size_t cap,size_t *length,UiTextHistory *history){
    UiEditResult result{};
    if(!detail::active_frame(c))return result;
    if(!detail::text_buffer_length(buffer,cap,length)||!detail::font_metrics_valid(font)){
        detail::fail(c,UI_INVALID);return result;
    }
    detail::interact(c,id,r);
    if(!detail::active_frame(c))return result;
    const bool same=c->focus==id;
    const bool pressed=c->input.left_pressed&&c->hot==id&&c->active==id;
    if(pressed){if(!same)detail::preedit_clear(c->preedit);c->focus=id;c->focus_touched=true;}
    const bool focused=c->focus==id;
    if(focused)c->focus_seen=true;
    const auto &s=c->config.style;
    UiInput in=c->input;
    // A simultaneous pointer press outside the old field must not grant its
    // clipboard action before the actual target has been routed.
    if(in.left_pressed&&!pressed&&(in.keys_pressed&(UI_COPY|UI_CUT|UI_PASTE|UI_UNDO|UI_REDO))){
        in.keys_pressed&=UI_SHIFT;in.text=nullptr;in.text_bytes=0;
    }
    if(!detail::text_edit(c->edit,inset(r,s.padding),font,1,fmaxf(1,s.border_width),buffer,cap,in,
         focused,same,pressed,c->active==id&&(c->input.left_down||c->input.left_released),length,&result,history))
        detail::fail(c,UI_INVALID);
    return result;
}
UiEditResult ui_text_input_update(UiContext *c,UiId id,UiRect r,const UiFont &font,char *buffer,size_t cap){
    return ui_text_input_update(c,id,r,font,buffer,cap,nullptr);
}
UiEditResult ui_text_input_update(UiContext *c,UiId id,UiRect r,const UiFont &font,char *buffer,size_t cap,UiTextHistory *history){
    size_t length{};auto result=edit_text(c,id,r,font,buffer,cap,&length,history);
    if(result.focused&&detail::active_frame(c)&&c->config.max_preedit_bytes){
        const auto &s=c->config.style;
        c->text_area_valid=detail::text_input_area(c->edit,inset(r,s.padding),c->clips[c->clip_count-1],
            font,1,fmaxf(1,s.border_width),buffer,length,&c->preedit,&c->text_area);
    }
    return result;
}
UiEditResult ui_text_input(UiContext *c,UiId id,UiRect r,const UiFont &font,char *buffer,size_t cap){
    return ui_text_input(c,id,r,font,buffer,cap,nullptr);
}
UiEditResult ui_text_input(UiContext *c,UiId id,UiRect r,const UiFont &font,char *buffer,size_t cap,UiTextHistory *history){
    size_t length{};auto result=edit_text(c,id,r,font,buffer,cap,&length,history);
    if(!detail::active_frame(c))return result;
    const auto &s=c->config.style;
    ui_fill(c,r,result.focused?s.active:detail::control_color(c,id));
    ui_border(c,r,s.border_width,result.focused?s.accent:s.border);
    UiTextInputArea area{};
    if(!detail::text_edit_draw(c,c->edit,inset(r,s.padding),font,1,fmaxf(1,s.border_width),buffer,length,
          result.focused,s.text,s.accent,s.text,&c->preedit,result.focused&&c->config.max_preedit_bytes?&area:nullptr))detail::fail(c,UI_INVALID);
    if(result.focused&&area.rect.width>0&&area.rect.height>0){c->text_area=area;c->text_area_valid=true;}
    return result;
}
} // namespace veingine::ui
