#pragma once
#include "veingine/ui/types.hpp"

namespace veingine::ui {
enum UiAxis { UI_HORIZONTAL, UI_VERTICAL };
// A nested layout allocates rectangles along one axis; cross-axis fills bounds.
bool ui_layout_begin(UiContext *, UiRect bounds, UiAxis, float spacing);
UiRect ui_layout_next(UiContext *, float extent);
float ui_layout_remaining(const UiContext *);
bool ui_layout_end(UiContext *);
// Caller owns offset; on wheel hover it is clamped, then content origin returned in content.
// Calls push/pop clip only, so custom layout, controls and draw commands are usable inside.
bool ui_scroll_begin(UiContext *, UiRect viewport, float content_height, float step, float *offset,
                     UiRect *content);
bool ui_scroll_end(UiContext *);
} // namespace veingine::ui
