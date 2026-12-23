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
    if (clicked)
        *value = !*value;
    const UiStyle &s = c->config.style;
    UiRect inner = inset(r, s.padding);
    float edge = fminf(inner.height, inner.width);
    UiRect box{inner.x, inner.y + (inner.height - edge) * .5f, edge, edge};
    ui_fill(c, box, detail::control_color(c, id));
    ui_border(c, box, s.border_width, s.border);
    if (*value)
        ui_fill(c, inset(box, edge * .22f), s.accent);
    float label_x = fminf(inner.x + inner.width, box.x + box.width + s.spacing);
    caption(c, {label_x, inner.y, inner.x + inner.width - label_x, inner.height}, font, label, false);
    return clicked;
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
static size_t previous(const char *text, size_t offset) {
    if (offset)
        do {
            --offset;
        } while (offset && (static_cast<uint8_t>(text[offset]) & 0xc0) == 0x80);
    return offset;
}
static size_t next(const char *text, size_t bytes, size_t offset) {
    if (offset < bytes)
        ui_utf8_next(text, bytes, &offset);
    return offset;
}
static size_t boundary(const char *text, size_t bytes, size_t offset) {
    if (offset > bytes)
        offset = bytes;
    while (offset < bytes && offset && (static_cast<uint8_t>(text[offset]) & 0xc0) == 0x80)
        --offset;
    return offset;
}
static bool insertable(uint32_t cp, size_t bytes) {
    return cp >= 32 && cp != 127 && (cp != 0xfffd || bytes == 3);
}
static bool valid_text(const char *text, size_t bytes) {
    for (size_t i = 0; i < bytes;) {
        size_t start = i;
        auto cp = ui_utf8_next(text, bytes, &i);
        if (!insertable(cp, i - start))
            return false;
    }
    return true;
}
static size_t mouse_cursor(const UiFont &font, const char *buffer, size_t length, float x) {
    float pen = 0;
    for (size_t offset = 0; offset < length;) {
        size_t start = offset;
        auto cp = ui_utf8_next(buffer, length, &offset);
        auto *g = ui_font_glyph(font, cp);
        float advance = g ? g->advance : 0;
        if (x < pen + advance * .5f)
            return start;
        pen += advance;
    }
    return length;
}
static bool erase_selection(UiContext *c, char *buffer, size_t &length) {
    size_t from = c->cursor < c->anchor ? c->cursor : c->anchor,
           to = c->cursor > c->anchor ? c->cursor : c->anchor;
    if (from == to)
        return false;
    memmove(buffer + from, buffer + to, length - to + 1);
    length -= to - from;
    c->cursor = c->anchor = from;
    return true;
}
UiStatus ui_text_focus(UiContext *c,UiId id,bool move_to_end){
    if(!c)return UI_INVALID;
    if(c->in_frame)return UI_FRAME_STATE;
    if(c->focus!=id||move_to_end){
        c->focus=id;c->cursor=c->anchor=SIZE_MAX;c->text_scroll=0;
        c->active=0;
    }
    return UI_OK;
}
static UiEditResult edit_text(UiContext *c, UiId id, UiRect r, const UiFont &font, char *buffer, size_t cap,size_t *out_length) {
    UiEditResult result{};
    if (!detail::active_frame(c))
        return result;
    if (!buffer || !cap) {
        detail::fail(c, UI_INVALID);
        return result;
    }
    auto *terminator = static_cast<const char *>(memchr(buffer, 0, cap));
    if (!terminator) {
        detail::fail(c, UI_INVALID);
        return result;
    }
    size_t length = size_t(terminator - buffer);
    if (!valid_text(buffer, length)) {
        detail::fail(c, UI_INVALID);
        return result;
    }
    detail::interact(c, id, r);
    if (!detail::active_frame(c))
        return result;
    const auto &s = c->config.style;
    UiRect inner = inset(r, s.padding);
    uint32_t keys = c->input.keys_pressed;
    bool pressed = c->input.left_pressed && c->hot == id && c->active == id;
    if (pressed) {
        bool same = c->focus == id;
        if (!same)
            c->text_scroll = 0;
        c->focus = id;
        c->cursor = mouse_cursor(font, buffer, length, c->input.mouse.x - inner.x + c->text_scroll);
        if (!same || !(keys & UI_SHIFT))
            c->anchor = c->cursor;
        c->focus_touched = true;
    }
    if (c->focus == id) {
        c->focus_seen = true;
        c->cursor = boundary(buffer, length, c->cursor);
        c->anchor = boundary(buffer, length, c->anchor);
        if (!pressed && c->active == id && (c->input.left_down || c->input.left_released))
            c->cursor = mouse_cursor(font, buffer, length, c->input.mouse.x - inner.x + c->text_scroll);
        if (keys & UI_SELECT_ALL) {
            c->anchor = 0;
            c->cursor = length;
        } else if (keys & (UI_HOME | UI_END | UI_LEFT | UI_RIGHT)) {
            if (keys & UI_HOME)
                c->cursor = 0;
            else if (keys & UI_END)
                c->cursor = length;
            else if (keys & UI_LEFT)
                c->cursor = !(keys & UI_SHIFT) && c->anchor != c->cursor
                                ? (c->anchor < c->cursor ? c->anchor : c->cursor)
                                : previous(buffer, c->cursor);
            else if (keys & UI_RIGHT)
                c->cursor = !(keys & UI_SHIFT) && c->anchor != c->cursor
                                ? (c->anchor > c->cursor ? c->anchor : c->cursor)
                                : next(buffer, length, c->cursor);
            if (!(keys & UI_SHIFT))
                c->anchor = c->cursor;
        }
        if (keys & UI_BACKSPACE) {
            if (c->anchor == c->cursor)
                c->anchor = previous(buffer, c->cursor);
            result.changed |= erase_selection(c, buffer, length);
        }
        if (keys & UI_DELETE) {
            if (c->anchor == c->cursor)
                c->anchor = next(buffer, length, c->cursor);
            result.changed |= erase_selection(c, buffer, length);
        }
        // A paste may contain many UTF-8 scalars. Count the accepted prefix
        // first, then move the trailing text once instead of once per scalar.
        const size_t selected = c->anchor > c->cursor ? c->anchor - c->cursor : c->cursor - c->anchor;
        const size_t room = cap - 1 - (length - selected);
        size_t accepted = 0, consumed = 0;
        for (size_t i = 0; i < c->input.text_bytes;) {
            const size_t start = i;
            const uint32_t cp = ui_utf8_next(c->input.text, c->input.text_bytes, &i);
            const size_t n = i - start;
            if (insertable(cp, n)) {
                if (n > room - accepted)
                    break;
                accepted += n;
            }
            consumed = i;
        }
        if (accepted) {
            erase_selection(c, buffer, length);
            memmove(buffer + c->cursor + accepted, buffer + c->cursor, length - c->cursor + 1);
            size_t written = 0;
            for (size_t i = 0; i < consumed;) {
                const size_t start = i;
                const uint32_t cp = ui_utf8_next(c->input.text, consumed, &i);
                const size_t n = i - start;
                if (insertable(cp, n)) {
                    memcpy(buffer + c->cursor + written, c->input.text + start, n);
                    written += n;
                }
            }
            c->cursor += accepted;
            c->anchor = c->cursor;
            length += accepted;
            result.changed = true;
        }
        result.submitted = (keys & UI_ENTER) != 0;
        result.focused = true;
    }
    if(result.focused){
        const float caret=ui_measure_text(font,buffer,c->cursor).x;
        const float width=fmaxf(1,s.border_width);
        const float max_scroll=fmaxf(0,ui_measure_text(font,buffer,length).x-inner.width+width);
        c->text_scroll=fminf(max_scroll,fmaxf(0,c->text_scroll));
        if(caret<c->text_scroll)c->text_scroll=caret;
        if(caret+width>c->text_scroll+inner.width)c->text_scroll=fmaxf(0,caret+width-inner.width);
    }
    *out_length=length;return result;
}
UiEditResult ui_text_input_update(UiContext *c,UiId id,UiRect r,const UiFont &font,char *buffer,size_t cap){
    size_t length{};return edit_text(c,id,r,font,buffer,cap,&length);
}
UiEditResult ui_text_input(UiContext *c,UiId id,UiRect r,const UiFont &font,char *buffer,size_t cap){
    size_t length{};auto result=edit_text(c,id,r,font,buffer,cap,&length);
    if(!detail::active_frame(c))return result;
    const auto &s=c->config.style;const UiRect inner=inset(r,s.padding);
    ui_fill(c, r, result.focused ? s.active : detail::control_color(c, id));
    ui_border(c, r, s.border_width, result.focused ? s.accent : s.border);
    if (ui_push_clip(c, inner)) {
        float caret = result.focused ? ui_measure_text(font, buffer, c->cursor).x : 0, scroll = 0;
        if(result.focused)scroll=c->text_scroll;
        UiPoint pos{inner.x - scroll, inner.y + fmaxf(0, (inner.height - font.line_height) * .5f)};
        if (result.focused && c->anchor != c->cursor) {
            float anchor = ui_measure_text(font, buffer, c->anchor).x;
            ui_fill(c,
                    {pos.x + fminf(caret, anchor), pos.y, fabsf(caret - anchor),
                     fminf(font.line_height, inner.height)},
                    s.accent);
        }
        ui_text(c, font, pos, buffer, length, s.text);
        if (result.focused)
            ui_fill(c,
                    {pos.x + caret, pos.y, fmaxf(1, s.border_width), fminf(font.line_height, inner.height)},
                    s.text);
        ui_pop_clip(c);
    }
    return result;
}
} // namespace veingine::ui
