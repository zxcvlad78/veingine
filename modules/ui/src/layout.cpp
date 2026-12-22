#include "internal.hpp"
#include <math.h>
namespace veingine::ui {
bool ui_layout_begin(UiContext *c, UiRect bounds, UiAxis axis, float gap) {
    if (!detail::active_frame(c))
        return false;
    if (!detail::rect_valid(bounds) || (axis != UI_HORIZONTAL && axis != UI_VERTICAL) || !isfinite(gap) ||
        gap < 0)
        return detail::fail(c, UI_INVALID);
    if (c->layout_count == c->config.max_depth)
        return detail::fail(c, UI_LIMIT);
    c->layouts[c->layout_count++] = {bounds, axis, 0, gap};
    return true;
}
UiRect ui_layout_next(UiContext *c, float extent) {
    if (!detail::active_frame(c) || !c->layout_count || !isfinite(extent) || extent < 0) {
        detail::fail(c, UI_INVALID);
        return {};
    }
    auto &l = c->layouts[c->layout_count - 1];
    float length = l.axis == UI_HORIZONTAL ? l.bounds.width : l.bounds.height;
    extent = fminf(extent, fmaxf(0, length - l.cursor));
    UiRect r = l.bounds;
    if (l.axis == UI_HORIZONTAL) {
        r.x += l.cursor;
        r.width = extent;
    } else {
        r.y += l.cursor;
        r.height = extent;
    }
    l.cursor = fminf(length, l.cursor + extent + l.spacing);
    return r;
}
float ui_layout_remaining(const UiContext *c) {
    if (!c || !c->in_frame || !c->layout_count)
        return 0;
    const auto &l = c->layouts[c->layout_count - 1];
    return fmaxf(0, (l.axis == UI_HORIZONTAL ? l.bounds.width : l.bounds.height) - l.cursor);
}
bool ui_layout_end(UiContext *c) {
    if (!c || !c->in_frame)
        return false;
    if (!c->layout_count)
        return detail::fail(c, UI_FRAME_STATE);
    --c->layout_count;
    return c->status == UI_OK;
}
bool ui_scroll_begin(UiContext *c, UiRect viewport, float height, float step, float *offset,
                     UiRect *content) {
    if (!detail::active_frame(c))
        return false;
    if (!offset || !content || !detail::rect_valid(viewport) || !isfinite(height) || height < 0 ||
        !isfinite(step) || step < 0 || !isfinite(*offset))
        return detail::fail(c, UI_INVALID);
    const float max = fmaxf(0, height - viewport.height);
    // The displayed scroll starts at the effective clamped offset. An old
    // raw offset outside a newly resized content area must not eat the wheel.
    double next = fmin(max, fmax(0, *offset));
    if (!c->wheel_used && c->input.wheel_y && max > 0 && step > 0 && detail::hover(c, viewport)) {
        next -= double(c->input.wheel_y) * step;
        c->wheel_used = true;
    }
    const float clamped = float(fmin(fmax(next, 0), max));
    UiRect result{viewport.x, viewport.y - clamped, viewport.width, height};
    if (!detail::rect_valid(result))
        return detail::fail(c, UI_INVALID);
    if (!ui_push_clip(c, viewport))
        return false;
    *offset = clamped;
    *content = result;
    return true;
}
bool ui_scroll_end(UiContext *c) { return ui_pop_clip(c); }
} // namespace veingine::ui
