#include "internal.hpp"
#include "veingine/ui/font.hpp"
#include <math.h>

namespace veingine::ui {
namespace detail {
static bool equal(UiRect a, UiRect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
bool quad(UiContext *c, UiRect r, UiRect uv, UiTexture tex, UiColor color) {
    if (!active_frame(c))
        return false;
    if (!rect_valid(r) || !rect_valid(uv) || !tex || !color_valid(color))
        return fail(c, UI_INVALID);
    UiRect clip = c->clips[c->clip_count - 1], vis = intersection(r, clip);
    if (vis.width <= 0 || vis.height <= 0 || color.a == 0)
        return true;
    bool merge = c->command_count && c->commands[c->command_count - 1].texture == tex &&
                 equal(c->commands[c->command_count - 1].clip, clip);
    if (c->config.max_vertices - c->vertex_count < 6 ||
        (!merge && c->command_count == c->config.max_commands))
        return fail(c, UI_LIMIT);
    if (!merge)
        c->commands[c->command_count++] = {tex, clip, c->vertex_count, 0};
    const float x = r.x, y = r.y, X = x + r.width, Y = y + r.height, u = uv.x, v = uv.y, U = u + uv.width,
                V = v + uv.height;
    UiVertex vertices[] = {{{x, y}, {u, v}, {color.r, color.g, color.b, color.a}},
                           {{X, y}, {U, v}, {color.r, color.g, color.b, color.a}},
                           {{X, Y}, {U, V}, {color.r, color.g, color.b, color.a}},
                           {{x, y}, {u, v}, {color.r, color.g, color.b, color.a}},
                           {{X, Y}, {U, V}, {color.r, color.g, color.b, color.a}},
                           {{x, Y}, {u, V}, {color.r, color.g, color.b, color.a}}};
    for (const auto &vertex : vertices)
        c->vertices[c->vertex_count++] = vertex;
    c->commands[c->command_count - 1].count += 6;
    return true;
}
} // namespace detail
UiStatus ui_draw_data(const UiContext *c, UiDrawData *out) {
    if (!out)
        return UI_INVALID;
    *out = {};
    if (!c)
        return UI_INVALID;
    if (c->in_frame || !c->published)
        return c->status == UI_OK ? UI_FRAME_STATE : c->status;
    *out = {c->vertices, c->commands, c->vertex_count, c->command_count};
    return UI_OK;
}
bool ui_push_clip(UiContext *c, UiRect r) {
    if (!detail::active_frame(c))
        return false;
    if (!detail::rect_valid(r))
        return detail::fail(c, UI_INVALID);
    if (c->clip_count == c->config.max_depth)
        return detail::fail(c, UI_LIMIT);
    c->clips[c->clip_count] = detail::intersection(c->clips[c->clip_count - 1], r);
    ++c->clip_count;
    return true;
}
bool ui_pop_clip(UiContext *c) {
    if (!c || !c->in_frame)
        return false;
    if (c->clip_count <= 1)
        return detail::fail(c, UI_FRAME_STATE);
    --c->clip_count;
    return c->status == UI_OK;
}
bool ui_fill(UiContext *c, UiRect r, UiColor color) {
    return c && detail::quad(c, r, {c->config.white_uv.x, c->config.white_uv.y, 0, 0},
                             c->config.white_texture, color);
}
bool ui_image(UiContext *c, UiRect r, UiRect uv, UiTexture texture, UiColor color) {
    return detail::quad(c, r, uv, texture, color);
}
bool ui_border(UiContext *c, UiRect r, float thickness, UiColor color) {
    if (!detail::active_frame(c))
        return false;
    if (!detail::rect_valid(r) || !isfinite(thickness) || thickness < 0)
        return detail::fail(c, UI_INVALID);
    float t = fminf(thickness, fminf(r.width, r.height) * .5f);
    if (t <= 0)
        return true;
    return ui_fill(c, {r.x, r.y, r.width, t}, color) &&
           ui_fill(c, {r.x, r.y + r.height - t, r.width, t}, color) &&
           ui_fill(c, {r.x, r.y + t, t, r.height - 2 * t}, color) &&
           ui_fill(c, {r.x + r.width - t, r.y + t, t, r.height - 2 * t}, color);
}
bool ui_text(UiContext *c, const UiFont &font, UiPoint pos, const char *text, size_t bytes, UiColor color) {
    if (!detail::active_frame(c))
        return false;
    if ((bytes && !text) || !font.texture || !isfinite(font.line_height) || font.line_height <= 0 ||
        !isfinite(font.ascent) || !isfinite(pos.x) || !isfinite(pos.y) || !detail::color_valid(color))
        return detail::fail(c, UI_INVALID);
    float x = pos.x, y = pos.y + font.ascent;
    for (size_t offset = 0; offset < bytes;) {
        uint32_t cp = ui_utf8_next(text, bytes, &offset);
        if (cp == '\n') {
            x = pos.x;
            y += font.line_height;
            continue;
        }
        if (cp == '\r')
            continue;
        auto *g = ui_font_glyph(font, cp);
        if (!g)
            continue;
        if (g->width > 0 && g->height > 0 &&
            !detail::quad(c, {x + g->bearing_x, y - g->bearing_y, g->width, g->height}, g->uv, font.texture,
                          color))
            return false;
        x += g->advance;
        if (!isfinite(x) || !isfinite(y))
            return detail::fail(c, UI_INVALID);
    }
    return true;
}
} // namespace veingine::ui
