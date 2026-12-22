#pragma once
#include "veingine/ui/context.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::editor {

struct ThemePalette {
    ui::UiColor background, header, sidebar, content, card, control, hover, pressed, selected, accent,
        accent_text, text, muted, border, viewport, grid, axis, axis_x, axis_y, axis_z;
};
struct ThemeMetrics {
    float radius, spacing, padding, row_height, header_height, font_size, border_width;
};
struct Theme {
    char name[64];
    ThemePalette palette;
    ThemeMetrics metrics;
};
struct ThemeError {
    char message[256];
    uint32_t line; // 0 for I/O/argument failures or missing required keys
};
// Complete UTF-8 name, 20 semantic colors (#RRGGBB or #RRGGBBAA), 7 decimal metrics.
// One key = value per line, blank lines and full-line # or ; comments allowed.
// Reject unknown, duplicate, missing, malformed keys and oversized files.
// On failure leaves *out unchanged; error is optional and reset on success.
bool theme_parse(const char *source, size_t bytes, Theme *out, ThemeError *error = nullptr);
bool theme_load(const char *path, Theme *out, ThemeError *error = nullptr);
ui::UiStyle theme_ui_style(const Theme &theme);

} // namespace veingine::editor
