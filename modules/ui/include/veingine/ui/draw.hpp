#pragma once
#include "veingine/ui/types.hpp"

namespace veingine::ui {
struct UiFont;
struct UiVertex {
    float position[2], uv[2], color[4];
};
struct UiCommand {
    UiTexture texture;
    UiRect clip;
    uint32_t first, count;
};
struct UiDrawData {
    const UiVertex *vertices;
    const UiCommand *commands;
    uint32_t vertex_count, command_count;
};
// Successful end publishes a bounded stream of contiguous, adjacent batched triangles.
UiStatus ui_draw_data(const UiContext *, UiDrawData *);
bool ui_push_clip(UiContext *, UiRect);
bool ui_pop_clip(UiContext *);
bool ui_fill(UiContext *, UiRect, UiColor);
// Solid convex quadrilateral in screen space, corners in perimeter order.
bool ui_quad(UiContext *, const UiPoint corners[4], UiColor);
// Screen-space stroke with square caps. Width is in logical UI pixels.
bool ui_line(UiContext *, UiPoint start, UiPoint end, float width, UiColor);
bool ui_image(UiContext *, UiRect, UiRect uv, UiTexture, UiColor tint);
bool ui_border(UiContext *, UiRect, float thickness, UiColor);
bool ui_text(UiContext *, const UiFont &, UiPoint top_left, const char *text, size_t bytes, UiColor);
bool ui_text_scaled(UiContext *, const UiFont &, UiPoint top_left, const char *text, size_t bytes, UiColor,
                    float scale);
} // namespace veingine::ui
