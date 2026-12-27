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
// Sparse nonzero horizontal adjustments, sorted by (left, right) codepoint.
struct UiKerningPair {
    uint32_t left, right;
    float adjustment;
};
struct UiFont {
    const UiGlyph *glyphs; // sorted, immutable while in use
    uint32_t glyph_count;
    float line_height, ascent;
    UiTexture texture;
    uint32_t fallback;    // 0 disables fallback
    float nominal_size{}; // raster height in logical pixels; 0 uses line_height
    const UiKerningPair *kerning{}; // sorted, immutable while in use
    uint32_t kerning_count{};
};
struct UiFontConfig {
    const char *path;
    uint32_t pixel_height, atlas_width, atlas_height, max_glyphs;
    const UiCodepointRange *ranges;
    uint32_t range_count, fallback;
    // Both zero disables kerning. Otherwise both must be positive.
    // Query budget bounds native glyph_count²; pair budget bounds stored pairs.
    uint64_t max_kerning_queries{};
    uint32_t max_kerning_pairs{};
};
// Optional FreeType builder; owns pixels, glyphs and kerning pairs; initialize with {}. Pixels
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
// Exact resolved glyph codepoints; no implicit missing-glyph fallback.
float ui_font_kerning(const UiFont &, uint32_t left, uint32_t right);
// Returns {0,0} for invalid metrics/input or overflowing measured extent.
UiPoint ui_measure_text(const UiFont &, const char *, size_t bytes);
// Single-line UTF-8 fit measured in unscaled font units. No allocation or
// text mutation; a too-narrow suffix produces an empty visible line.
inline constexpr char ui_ellipsis[]="...";
struct UiTextFit {size_t prefix_bytes{};float prefix_width{},width{};bool ellipsis{};};
bool ui_fit_text_line(const UiFont &,const char *,size_t bytes,float available,UiTextFit *);
// One word-wrapped line, including bytes consumed through its separator.
// UTF-8 scalar boundaries, no allocation; a too-wide single glyph still consumes
// that scalar so callers can clip it and always make forward progress.
struct UiWrappedLine {size_t bytes{},consumed{};float width{};};
bool ui_wrap_text_line(const UiFont &,const char *,size_t bytes,float available,UiWrappedLine *);

// Advances by one valid UTF-8 scalar; malformed sequence consumes one byte as U+FFFD.
uint32_t ui_utf8_next(const char *, size_t bytes, size_t *offset);
} // namespace veingine::ui
