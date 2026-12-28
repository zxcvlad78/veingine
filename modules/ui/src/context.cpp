#include "internal.hpp"
#include "veingine/ui/interaction.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::ui {
UiId ui_id(const char *text, UiId seed) {
    if (!text)
        return 0;
    uint64_t hash = UINT64_C(14695981039346656037) ^ seed;
    for (; *text; ++text) {
        hash ^= static_cast<unsigned char>(*text);
        hash *= UINT64_C(1099511628211);
    }
    return hash ? hash : 1;
}
namespace detail {
bool rect_valid(UiRect r) {
    return isfinite(r.x) && isfinite(r.y) && isfinite(r.width) && isfinite(r.height) && r.width >= 0 &&
           r.height >= 0 && isfinite(r.x + r.width) && isfinite(r.y + r.height);
}
bool color_valid(UiColor c) {
    return isfinite(c.r) && isfinite(c.g) && isfinite(c.b) && isfinite(c.a) && c.r >= 0 && c.r <= 1 &&
           c.g >= 0 && c.g <= 1 && c.b >= 0 && c.b <= 1 && c.a >= 0 && c.a <= 1;
}
UiRect intersection(UiRect a, UiRect b) {
    float x = fmaxf(a.x, b.x), y = fmaxf(a.y, b.y);
    return {x, y, fmaxf(0, fminf(a.x + a.width, b.x + b.width) - x),
            fmaxf(0, fminf(a.y + a.height, b.y + b.height) - y)};
}
bool contains(UiRect r, UiPoint p) {
    return r.width > 0 && r.height > 0 && p.x >= r.x && p.y >= r.y && p.x < r.x + r.width &&
           p.y < r.y + r.height;
}
bool active_frame(UiContext *c) { return c && c->in_frame && c->status == UI_OK; }
bool fail(UiContext *c, UiStatus status) {
    if (c && c->in_frame && c->status == UI_OK)
        c->status = status;
    return false;
}
bool hover(UiContext *c, UiRect r) {
    return active_frame(c) && contains(intersection(r, c->clips[c->clip_count - 1]), c->input.mouse);
}
bool interact(UiContext *c, UiId id, UiRect r) { return ui_control(c, id, r).clicked; }
UiColor control_color(const UiContext *c, UiId id) {
    return c->active == id ? c->config.style.active
           : c->hot == id  ? c->config.style.hover
                           : c->config.style.normal;
}
} // namespace detail
UiInteraction ui_control(UiContext *c, UiId id, UiRect r) {
    if (!detail::active_frame(c))
        return {};
    if (!id || !detail::rect_valid(r)) {
        detail::fail(c, UI_INVALID);
        return {};
    }
    bool over = detail::hover(c, r) && (!c->hot || c->hot == id);
    if (over)
        c->hot = id;
    bool pressed = over && c->input.left_pressed && !c->active;
    if (pressed)
        c->active = id;
    bool captured = c->active == id, released = captured && c->input.left_released;
    return {over, pressed, captured && c->input.left_down, released, over && released};
}
bool ui_text_selection(const UiContext *c, UiId id, size_t *first, size_t *last) {
    if (!c || !id || c->focus != id || !first || !last)
        return false;
    *first = c->edit.cursor < c->edit.anchor ? c->edit.cursor : c->edit.anchor;
    *last = c->edit.cursor > c->edit.anchor ? c->edit.cursor : c->edit.anchor;
    return true;
}
static bool style_valid(const UiStyle &s) {
    return detail::color_valid(s.panel) && detail::color_valid(s.normal) && detail::color_valid(s.hover) &&
           detail::color_valid(s.active) && detail::color_valid(s.border) && detail::color_valid(s.text) &&
           detail::color_valid(s.accent) && isfinite(s.padding) && s.padding >= 0 &&
           isfinite(s.border_width) && s.border_width >= 0 && isfinite(s.spacing) && s.spacing >= 0;
}
static bool account(size_t &n, size_t count, size_t item) {
    if (count > (SIZE_MAX - n) / item)
        return false;
    n += count * item;
    return true;
}
UiContext *ui_create(UiConfig config) {
    if (config.max_vertices < 6 || !config.max_commands || !config.max_depth || !config.white_texture ||
        !style_valid(config.style) || !isfinite(config.white_uv.x) || !isfinite(config.white_uv.y) ||
        config.white_uv.x < 0 || config.white_uv.x > 1 || config.white_uv.y < 0 || config.white_uv.y > 1)
        return nullptr;
    size_t n = sizeof(UiContext);
    if (!account(n, config.max_vertices, sizeof(UiVertex)) ||
        !account(n, config.max_commands, sizeof(UiCommand)) ||
        !account(n, config.max_depth, sizeof(UiRect)) || !account(n, config.max_depth, sizeof(Layout)) ||
        !account(n,config.max_preedit_bytes,1))
        return nullptr;
    auto *c = static_cast<UiContext *>(calloc(1, sizeof(UiContext)));
    if (!c)
        return nullptr;
    c->config = config;
    c->allocated_bytes = n;
    c->vertices = static_cast<UiVertex *>(malloc(size_t(config.max_vertices) * sizeof(UiVertex)));
    c->commands = static_cast<UiCommand *>(malloc(size_t(config.max_commands) * sizeof(UiCommand)));
    c->clips = static_cast<UiRect *>(malloc(size_t(config.max_depth) * sizeof(UiRect)));
    c->layouts = static_cast<Layout *>(malloc(size_t(config.max_depth) * sizeof(Layout)));
    if(config.max_preedit_bytes)c->preedit.storage=static_cast<char *>(malloc(config.max_preedit_bytes));
    c->preedit.capacity=config.max_preedit_bytes;
    if (!c->vertices || !c->commands || !c->clips || !c->layouts || (config.max_preedit_bytes&&!c->preedit.storage)) {
        ui_destroy(c);
        return nullptr;
    }
    return c;
}
void ui_destroy(UiContext *c) {
    if (!c)
        return;
    free(c->vertices);
    free(c->commands);
    free(c->clips);
    free(c->layouts);
    free(c->preedit.storage);
    free(c);
}
UiStatus ui_begin(UiContext *c, UiRect viewport, const UiInput &in) {
    if (!c || !detail::rect_valid(viewport) || viewport.width <= 0 || viewport.height <= 0 ||
        !isfinite(in.mouse.x) || !isfinite(in.mouse.y) || !isfinite(in.wheel_y) ||
        (in.text_bytes && !in.text))
        return UI_INVALID;
    if (c->in_frame)
        return UI_FRAME_STATE;
    c->text_area_valid=false;
    c->input = in;
    detail::preedit_route(c->preedit,c->input,c->focus!=0);
    c->vertex_count = c->command_count = c->layout_count = 0;
    c->clip_count = 1;
    c->clips[0] = viewport;
    c->status = UI_OK;
    c->in_frame = true;
    c->published = false;
    c->hot = 0;
    c->focus_touched = false;
    c->focus_seen = false;
    c->wheel_used = false;
    if (!in.left_down && !in.left_released)
        c->active = 0;
    if (c->input.keys_pressed & UI_ESCAPE){
        c->focus = 0;detail::preedit_clear(c->preedit);
    }
    return UI_OK;
}
UiStatus ui_end(UiContext *c) {
    if (!c || !c->in_frame)
        return UI_FRAME_STATE;
    if (c->status == UI_OK && (c->clip_count != 1 || c->layout_count))
        c->status = UI_FRAME_STATE;
    if (c->input.left_released || !c->input.left_down)
        c->active = 0;
    if (!c->focus_seen || (c->input.left_pressed && !c->focus_touched)){
        c->focus = 0;detail::preedit_clear(c->preedit);
    }
    c->in_frame = false;
    c->published = c->status == UI_OK;
    c->input.text = nullptr;
    c->input.text_bytes = 0;
    c->input.preedit={};
    return c->status;
}
UiStats ui_stats(const UiContext *c) {
    return c ? UiStats{c->vertex_count, c->command_count, c->allocated_bytes} : UiStats{};
}
UiStatus ui_get_style(const UiContext *c,UiStyle *style){
    if(!c||!style)return UI_INVALID;
    *style=c->config.style;return UI_OK;
}
UiStatus ui_set_style(UiContext *c, const UiStyle &style) {
    if (!c || !style_valid(style))
        return UI_INVALID;
    if (c->in_frame)
        return UI_FRAME_STATE;
    c->config.style = style;
    return UI_OK;
}
UiId ui_hot(const UiContext *c) { return c ? c->hot : 0; }
UiId ui_active(const UiContext *c) { return c ? c->active : 0; }
UiId ui_focused(const UiContext *c) { return c ? c->focus : 0; }
bool ui_preedit_active(const UiContext *c){return c&&c->focus&&c->preedit.length;}
bool ui_text_input_area(const UiContext *c,UiTextInputArea *out){
    if(!c||!out||!c->focus||!c->text_area_valid)return false;
    *out=c->text_area;return true;
}
} // namespace veingine::ui
