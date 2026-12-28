#pragma once
#include "veingine/ui/types.hpp"

namespace veingine::ui {
// Fixed representation permits validation of invalid authored axis values.
enum UiAxis : uint32_t { UI_HORIZONTAL, UI_VERTICAL };
// A nested layout allocates rectangles along one axis; cross-axis fills bounds.
bool ui_layout_begin(UiContext *, UiRect bounds, UiAxis, float spacing);
UiRect ui_layout_next(UiContext *, float extent);
float ui_layout_remaining(const UiContext *);
bool ui_layout_end(UiContext *);
// Caller owns offset; clamp to the current range before applying wheel motion,
// then return content origin. A hovered region with no overflow or step zero
// does not consume wheel input.
// Calls push/pop clip only, so custom layout, controls and draw commands are usable inside.
bool ui_scroll_begin(UiContext *, UiRect viewport, float content_height, float step, float *offset,
                     UiRect *content);
bool ui_scroll_end(UiContext *);
} // namespace veingine::ui
