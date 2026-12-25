#pragma once
#include "veingine/ui/types.hpp"

namespace veingine::ui {
struct UiCodepointRange {
    uint32_t first, last;
}; // inclusive, sorted, disjoint
struct UiGlyph {
    uint32_t codepoint;
    float width, height, bearing_x, bearing_y, advance; // finite, dimensions/advance nonnegative
    UiRect uv;
};
struct UiFont {
    const UiGlyph *glyphs; // sorted, immutable while in use
    uint32_t glyph_count;
    float line_height, ascent;
    UiTexture texture;
    uint32_t fallback;    // 0 disables fallback
    float nominal_size{}; // raster height in logical pixels; 0 uses line_height
};
struct UiFontConfig {
    const char *path;
    uint32_t pixel_height, atlas_width, atlas_height, max_glyphs;
    const UiCodepointRange *ranges;
    uint32_t range_count, fallback;
};
// Optional FreeType builder; owns pixels and glyphs; initialize with {}. Pixels
// contain width*height coverage bytes. Upload a mask8 texture sampling as
// (1,1,1,coverage), then set font.texture. Texel (0,0) is opaque; set
// UiConfig.white_uv to its center.
// No allocations during rendering.
struct UiFontAtlas {
    UiFont font;
    uint8_t *pixels;
    uint32_t width, height;
};
UiStatus ui_font_build(UiFontAtlas *, const UiFontConfig &);
// Uses borrowed font bytes only during this call; config.path is ignored.
// On failure the output is unchanged, as with ui_font_build.
UiStatus ui_font_build_memory(UiFontAtlas *, const uint8_t *bytes, size_t size, const UiFontConfig &);
void ui_font_release_pixels(UiFontAtlas *); // after GPU upload; retains glyph metadata
void ui_font_destroy(UiFontAtlas *);
const UiGlyph *ui_font_glyph(const UiFont &, uint32_t codepoint);
// Returns {0,0} for invalid metrics/input or overflowing measured extent.
UiPoint ui_measure_text(const UiFont &, const char *, size_t bytes);
// Single-line UTF-8 fit measured in unscaled font units. No allocation or
// text mutation; a too-narrow suffix produces an empty visible line.
inline constexpr char ui_ellipsis[]="...";
struct UiTextFit {size_t prefix_bytes{};float prefix_width{},width{};bool ellipsis{};};
bool ui_fit_text_line(const UiFont &,const char *,size_t bytes,float available,UiTextFit *);
// Advances by one valid UTF-8 scalar; malformed sequence consumes one byte as U+FFFD.
uint32_t ui_utf8_next(const char *, size_t bytes, size_t *offset);
} // namespace veingine::ui
