#pragma once
#include "veingine/ui/types.hpp"

namespace veingine::ui {
struct UiStyle {
    UiColor panel, normal, hover, active, border, text, accent;
    float padding, border_width, spacing;
};
// Optional explicit starting palette; clients can replace every value.
UiStyle ui_style_dark();
struct UiConfig {
    uint32_t max_vertices, max_commands, max_depth;
    UiTexture white_texture; // caller supplies a white RGBA texture
    UiStyle style;
    UiPoint white_uv{.5f, .5f}; // use atlas white texel to batch solids and text together
};
enum UiKey : uint32_t {
    UI_LEFT = 1u << 0,
    UI_RIGHT = 1u << 1,
    UI_HOME = 1u << 2,
    UI_END = 1u << 3,
    UI_BACKSPACE = 1u << 4,
    UI_DELETE = 1u << 5,
    UI_ENTER = 1u << 6,
    UI_ESCAPE = 1u << 7,
    UI_SHIFT = 1u << 8, // held modifier
    UI_SELECT_ALL = 1u << 9
};
struct UiInput {
    UiPoint mouse;
    float wheel_y; // positive means scroll towards top
    bool left_down, left_pressed, left_released;
    uint32_t keys_pressed;
    const char *text; // UTF-8 bytes, may be null if text_bytes == 0; borrowed through ui_end; disjoint from
                      // editable buffers
    size_t text_bytes;
};
struct UiStats {
    uint32_t vertices, commands;
    size_t allocated_bytes;
};
UiContext *ui_create(UiConfig);
void ui_destroy(UiContext *);
// One owner thread. A frame consumes input once; draw data valid until next successful begin.
UiStatus ui_begin(UiContext *, UiRect viewport, const UiInput &);
UiStatus ui_end(UiContext *);
UiStats ui_stats(const UiContext *);
UiStatus ui_set_style(UiContext *, const UiStyle &); // outside frame only
UiId ui_hot(const UiContext *);
UiId ui_active(const UiContext *);
UiId ui_focused(const UiContext *);
} // namespace veingine::ui
