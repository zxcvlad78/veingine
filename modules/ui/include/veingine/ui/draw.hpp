#pragma once
#include "veingine/ui/types.hpp"

namespace veingine::ui {
struct UiFont;
struct UiTextFit;
// Atlas frame: independent center, two rail strips (reused on opposite
// sides), and four corners. Rail and corner sizes scale together when
// the rectangle is too small. All dimensions in logical pixels.
struct Frame {
    UiTexture texture{};
    UiRect center,horizontal,vertical,top_left,top_right,bottom_left,bottom_right;
    UiColor tint{1,1,1,1};
    float border{},corner_ratio=2,rail_ratio=4;
};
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
bool ui_frame_valid(const Frame &);
bool ui_frame(UiContext *, UiRect, const Frame &);
bool ui_border(UiContext *, UiRect, float thickness, UiColor);
bool ui_text(UiContext *, const UiFont &, UiPoint top_left, const char *text, size_t bytes, UiColor);
bool ui_text_scaled(UiContext *, const UiFont &, UiPoint top_left, const char *text, size_t bytes, UiColor,
                    float scale);
// Draw the previously measured prefix and optional suffix using one fit.
bool ui_text_fitted(UiContext *,const UiFont &,UiPoint,const char *,size_t bytes,UiColor,float scale,const UiTextFit &);
} // namespace veingine::ui
