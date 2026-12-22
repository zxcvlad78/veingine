#pragma once
#include "veingine/ui/context.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui/layout.hpp"

namespace veingine::ui {
struct Layout {
    UiRect bounds;
    UiAxis axis;
    float cursor, spacing;
};
struct UiContext {
    UiConfig config;
    UiVertex *vertices;
    UiCommand *commands;
    UiRect *clips;
    Layout *layouts;
    UiInput input;
    uint32_t vertex_count, command_count, clip_count, layout_count;
    UiStatus status;
    UiId hot, active, focus;
    size_t cursor, anchor;
    float text_scroll;
    bool in_frame, published, focus_touched, focus_seen, wheel_used;
    size_t allocated_bytes;
};
namespace detail {
bool active_frame(UiContext *);
bool fail(UiContext *, UiStatus);
bool rect_valid(UiRect);
bool color_valid(UiColor);
bool font_metrics_valid(const UiFont &);
bool glyph_metrics_valid(const UiGlyph &);
UiRect intersection(UiRect, UiRect);
bool contains(UiRect, UiPoint);
bool hover(UiContext *, UiRect);
bool interact(UiContext *, UiId, UiRect);
UiColor control_color(const UiContext *, UiId);
bool quad(UiContext *, UiRect, UiRect uv, UiTexture, UiColor);
bool append(UiContext *, const UiVertex *, uint32_t count, UiTexture);
} // namespace detail
} // namespace veingine::ui
