#include "internal.hpp"
#include "veingine/ui/font.hpp"
#include <math.h>
#include <string.h>

namespace veingine::ui {
namespace detail {
static bool equal(UiRect a, UiRect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
bool append(UiContext *c, const UiVertex *vertices, uint32_t count, UiTexture tex) {
    if (!active_frame(c))
        return false;
    if (!count)
        return true;
    UiRect clip = c->clips[c->clip_count - 1];
    if (clip.width <= 0 || clip.height <= 0)
        return true;
    bool merge = c->command_count && c->commands[c->command_count - 1].texture == tex &&
                 equal(c->commands[c->command_count - 1].clip, clip);
    if (count > c->config.max_vertices - c->vertex_count ||
        (!merge && c->command_count == c->config.max_commands))
        return fail(c, UI_LIMIT);
    if (!merge)
        c->commands[c->command_count++] = {tex, clip, c->vertex_count, 0};
    memcpy(c->vertices + c->vertex_count, vertices, size_t(count) * sizeof(UiVertex));
    c->vertex_count += count;
    c->commands[c->command_count - 1].count += count;
    return true;
}
bool quad(UiContext *c, UiRect r, UiRect uv, UiTexture tex, UiColor color) {
    if (!active_frame(c))
        return false;
    // UV extents may be negative for flipped render-target images.
    if (!rect_valid(r) || !isfinite(uv.x) || !isfinite(uv.y) || !isfinite(uv.width) || !isfinite(uv.height) ||
        !isfinite(uv.x + uv.width) || !isfinite(uv.y + uv.height) || !tex || !color_valid(color))
        return fail(c, UI_INVALID);
    UiRect clip = c->clips[c->clip_count - 1], vis = intersection(r, clip);
    if (vis.width <= 0 || vis.height <= 0 || color.a == 0)
        return true;
    const float x = r.x, y = r.y, X = x + r.width, Y = y + r.height, u = uv.x, v = uv.y, U = u + uv.width,
                V = v + uv.height;
    UiVertex vertices[] = {{{x, y}, {u, v}, {color.r, color.g, color.b, color.a}},
                           {{X, y}, {U, v}, {color.r, color.g, color.b, color.a}},
                           {{X, Y}, {U, V}, {color.r, color.g, color.b, color.a}},
                           {{x, y}, {u, v}, {color.r, color.g, color.b, color.a}},
                           {{X, Y}, {U, V}, {color.r, color.g, color.b, color.a}},
                           {{x, Y}, {u, V}, {color.r, color.g, color.b, color.a}}};
    return append(c, vertices, 6, tex);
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
    if (!detail::rect_valid(r) || !isfinite(thickness) || thickness < 0 || !detail::color_valid(color))
        return detail::fail(c, UI_INVALID);
    float t = fminf(thickness, fminf(r.width, r.height) * .5f);
    if (t <= 0)
        return true;
    return ui_fill(c, {r.x, r.y, r.width, t}, color) &&
           ui_fill(c, {r.x, r.y + r.height - t, r.width, t}, color) &&
           ui_fill(c, {r.x, r.y + t, t, r.height - 2 * t}, color) &&
           ui_fill(c, {r.x + r.width - t, r.y + t, t, r.height - 2 * t}, color);
}
bool ui_text_scaled(UiContext *c, const UiFont &font, UiPoint pos, const char *text, size_t bytes,
                    UiColor color, float scale) {
    if (!detail::active_frame(c))
        return false;
    if ((bytes && !text) || !font.texture || !detail::font_metrics_valid(font) || !isfinite(scale) ||
        scale <= 0 || !isfinite(pos.x) || !isfinite(pos.y) || !detail::color_valid(color))
        return detail::fail(c, UI_INVALID);
    const float line = font.line_height * scale;
    float x = pos.x, y = pos.y + font.ascent * scale;
    if (!isfinite(line) || !isfinite(y))
        return detail::fail(c, UI_INVALID);
    for (size_t offset = 0; offset < bytes;) {
        uint32_t cp = ui_utf8_next(text, bytes, &offset);
        if (cp == '\n') {
            x = pos.x;
            y += line;
            if (!isfinite(y))
                return detail::fail(c, UI_INVALID);
            continue;
        }
        if (cp == '\r')
            continue;
        auto *g = ui_font_glyph(font, cp);
        if (!g)
            continue;
        if (!detail::glyph_metrics_valid(*g))
            return detail::fail(c, UI_INVALID);
        if (g->width > 0 && g->height > 0 &&
            !detail::quad(
                c, {x + g->bearing_x * scale, y - g->bearing_y * scale, g->width * scale, g->height * scale},
                g->uv, font.texture, color))
            return false;
        x += g->advance * scale;
        if (!isfinite(x) || !isfinite(y))
            return detail::fail(c, UI_INVALID);
    }
    return true;
}
bool ui_text(UiContext *c, const UiFont &font, UiPoint pos, const char *text, size_t bytes, UiColor color) {
    return ui_text_scaled(c, font, pos, text, bytes, color, 1);
}
} // namespace veingine::ui
