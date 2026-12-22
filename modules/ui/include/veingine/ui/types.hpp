#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::ui {
struct UiContext;
using UiId = uint64_t;      // zero is reserved; IDs must be stable and unique within a frame
using UiTexture = uint32_t; // nonzero, interpreted by the client/backend
struct UiPoint {
    float x, y;
};
struct UiRect {
    float x, y, width, height;
};
struct UiColor {
    float r, g, b, a;
}; // straight alpha, [0,1]
enum UiStatus { UI_OK, UI_INVALID, UI_LIMIT, UI_MEMORY, UI_FRAME_STATE, UI_FONT_ERROR };
UiId ui_id(const char *text, UiId seed = 0);
} // namespace veingine::ui
