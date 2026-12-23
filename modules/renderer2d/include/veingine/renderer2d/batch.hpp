#pragma once
#include "veingine/graphics/types.hpp"
namespace veingine::renderer2d {
enum class BlendMode { alpha, opaque, additive };
struct Batch2D {
    uint32_t vao{}, vbo{}, program{};
    int viewport_uniform{}, texture_uniform{};
    size_t capacity{};
};
struct Vertex2D {
    float position[2], uv[2], color[4];
};
bool batch2d_create(Batch2D *, uint32_t program, graphics::RenderError *);
void batch2d_destroy(Batch2D *); // program belongs to caller
// Draw owns filled 2D raster state, texture-owned sampling, viewport/blend/
// clip; framebuffer and GL_FRAMEBUFFER_SRGB policy remain caller-owned. Does
// not restore previous state; blend/scissor disabled on return.
bool batch2d_draw(Batch2D *, uint32_t texture, const void *packed_vertices, size_t count, int logical_width,
                  int logical_height, graphics::Viewport, graphics::RenderError *,
                  BlendMode = BlendMode::alpha, const graphics::Viewport *clip = nullptr);
} // namespace veingine::renderer2d
