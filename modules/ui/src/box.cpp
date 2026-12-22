#include "veingine/ui/box.hpp"
#include "internal.hpp"
#include <math.h>
namespace veingine::ui {
namespace {
constexpr uint32_t max_segments = 16, max_points = 4 * (max_segments + 1);
struct Radius {
    float x, y;
};
static bool nonnegative(float v) { return isfinite(v) && v >= 0; }
static void normalize(UiRect r, Radius *v) {
    double ratio = 1;
    double sums[] = {double(v[0].x) + v[1].x, double(v[2].x) + v[3].x, double(v[0].y) + v[3].y,
                     double(v[1].y) + v[2].y};
    for (unsigned k = 0; k < 4; ++k)
        if (sums[k] > 0)
            ratio = fmin(ratio, (k < 2 ? r.width : r.height) / sums[k]);
    for (unsigned k = 0; k < 4; ++k) {
        v[k].x = float(v[k].x * ratio);
        v[k].y = float(v[k].y * ratio);
    }
}
static uint32_t outline(UiRect r, const Radius *v, uint32_t segments, UiPoint *out) {
    // Traversal: top-right, bottom-right, bottom-left, top-left.
    constexpr float half_pi = 1.57079632679489661923f;
    UiPoint center[] = {{r.x + r.width - v[1].x, r.y + v[1].y},
                        {r.x + r.width - v[2].x, r.y + r.height - v[2].y},
                        {r.x + v[3].x, r.y + r.height - v[3].y},
                        {r.x + v[0].x, r.y + v[0].y}};
    uint32_t n = 0;
    for (uint32_t corner = 0; corner < 4; ++corner) {
        const Radius s = v[(corner + 1) % 4];
        for (uint32_t i = 0; i <= segments; ++i) {
            float theta = half_pi * (float(corner) - 1 + float(i) / segments);
            out[n++] = {center[corner].x + s.x * cosf(theta), center[corner].y + s.y * sinf(theta)};
        }
    }
    return n;
}
static UiVertex vertex(UiPoint p, UiPoint uv, UiColor c) {
    return {{p.x, p.y}, {uv.x, uv.y}, {c.r, c.g, c.b, c.a}};
}
} // namespace
bool ui_box(UiContext *c, UiRect box, UiColor bg, UiColor border, UiEdgeWidths w, UiCorners corners) {
    if (!detail::active_frame(c))
        return false;
    if (!detail::rect_valid(box) || !detail::color_valid(bg) || !detail::color_valid(border) ||
        !nonnegative(w.top) || !nonnegative(w.right) || !nonnegative(w.bottom) || !nonnegative(w.left) ||
        !nonnegative(corners.top_left) || !nonnegative(corners.top_right) ||
        !nonnegative(corners.bottom_right) || !nonnegative(corners.bottom_left))
        return detail::fail(c, UI_INVALID);
    auto vis = detail::intersection(box, c->clips[c->clip_count - 1]);
    if (vis.width <= 0 || vis.height <= 0)
        return true;
    double sx = double(w.left) + w.right, sy = double(w.top) + w.bottom;
    if (sx > box.width) {
        w.left = float(double(w.left) * box.width / sx);
        w.right = box.width - w.left;
    }
    if (sy > box.height) {
        w.top = float(double(w.top) * box.height / sy);
        w.bottom = box.height - w.top;
    }
    float radius =
        fmaxf(fmaxf(corners.top_left, corners.top_right), fmaxf(corners.bottom_right, corners.bottom_left));
    if (radius == 0 && (border.a == 0 || (!w.top && !w.right && !w.bottom && !w.left)))
        return ui_fill(c, box, bg);
    if (radius == 0) {
        return ui_fill(c, box, bg) && ui_fill(c, {box.x, box.y, box.width, w.top}, border) &&
               ui_fill(c, {box.x, box.y + box.height - w.bottom, box.width, w.bottom}, border) &&
               ui_fill(c, {box.x, box.y + w.top, w.left, fmaxf(0, box.height - w.top - w.bottom)}, border) &&
               ui_fill(c,
                       {box.x + box.width - w.right, box.y + w.top, w.right,
                        fmaxf(0, box.height - w.top - w.bottom)},
                       border);
    }
    Radius outer_r[] = {{corners.top_left, corners.top_left},
                        {corners.top_right, corners.top_right},
                        {corners.bottom_right, corners.bottom_right},
                        {corners.bottom_left, corners.bottom_left}};
    normalize(box, outer_r);
    UiRect inner{box.x + w.left, box.y + w.top, fmaxf(0, box.width - w.left - w.right),
                 fmaxf(0, box.height - w.top - w.bottom)};
    Radius inner_r[] = {{fmaxf(0, outer_r[0].x - w.left), fmaxf(0, outer_r[0].y - w.top)},
                        {fmaxf(0, outer_r[1].x - w.right), fmaxf(0, outer_r[1].y - w.top)},
                        {fmaxf(0, outer_r[2].x - w.right), fmaxf(0, outer_r[2].y - w.bottom)},
                        {fmaxf(0, outer_r[3].x - w.left), fmaxf(0, outer_r[3].y - w.bottom)}};
    normalize(inner, inner_r);
    uint32_t segments = uint32_t(fminf(max_segments, fmaxf(1, ceilf(sqrtf(radius)))));
    UiPoint outer[max_points], inside[max_points];
    uint32_t n = outline(box, outer_r, segments, outer);
    outline(inner, inner_r, segments, inside);
    UiVertex tris[max_points * 9];
    uint32_t count = 0;
    UiPoint uv = c->config.white_uv, center{box.x + box.width * .5f, box.y + box.height * .5f};
    if (bg.a > 0)
        for (uint32_t i = 0; i < n; ++i) {
            auto next = (i + 1) % n;
            tris[count++] = vertex(center, uv, bg);
            tris[count++] = vertex(outer[i], uv, bg);
            tris[count++] = vertex(outer[next], uv, bg);
        }
    if (border.a > 0 && (w.top || w.right || w.bottom || w.left))
        for (uint32_t i = 0; i < n; ++i) {
            auto next = (i + 1) % n;
            tris[count++] = vertex(outer[i], uv, border);
            tris[count++] = vertex(outer[next], uv, border);
            tris[count++] = vertex(inside[next], uv, border);
            tris[count++] = vertex(outer[i], uv, border);
            tris[count++] = vertex(inside[next], uv, border);
            tris[count++] = vertex(inside[i], uv, border);
        }
    return detail::append(c, tris, count, c->config.white_texture);
}
} // namespace veingine::ui
