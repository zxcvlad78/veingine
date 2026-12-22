#pragma once
#include "veingine/graphics/types.hpp"
#include "veingine/ui/draw.hpp"
namespace veingine::ui_gl {
// Single GL context owner. Do not copy. Create/destroy with context current.
struct UiGlRenderer {
    uint32_t program{}, vao{}, vbo{};
    int viewport_uniform{}, texture_uniform{};
    size_t capacity{};
};
bool ui_gl_create(UiGlRenderer *, graphics::RenderError *);
void ui_gl_destroy(UiGlRenderer *);
// Data coordinates: logical top-left origin (0,0); viewport is physical GL pixels.
// Client binds framebuffer; texture tokens are live GL texture IDs. Uploads the entire frame once.
// Caller must handle pending GL errors before drawing (failure before state changes).
// Sets viewport, program, texture unit 0 (texture-owned sampling), VAO,
// filled polygons and all color channels. Disables depth/cull/stencil, rasterizer
// discard and color logic op; exits with blend/scissor disabled. Does not restore
// previous GL state.
bool ui_gl_draw(UiGlRenderer *, const ui::UiDrawData &, int logical_width, int logical_height,
                graphics::Viewport, graphics::RenderError *);
} // namespace veingine::ui_gl
