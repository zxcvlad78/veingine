#pragma once
#include "veingine/ui/types.hpp"
namespace veingine::ui {
struct UiEdgeWidths {
    float top, right, bottom, left;
};
struct UiCorners {
    float top_left, top_right, bottom_right, bottom_left;
};
// Typed paint primitive: per-edge borders and per-corner radii, no style parser.
bool ui_box(UiContext *, UiRect, UiColor background, UiColor border, UiEdgeWidths, UiCorners);
} // namespace veingine::ui
