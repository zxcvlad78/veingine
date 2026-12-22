#pragma once
#include "veingine/graphics.hpp"
namespace veingine {
enum class BlendMode { alpha, opaque, additive };
struct Batch2D {
    uint32_t vao{}, vbo{}, program{};
    int viewport_uniform{}, texture_uniform{};
    size_t capacity{};
};
struct Vertex2D {
    float position[2], uv[2], color[4];
};
bool batch2d_create(Batch2D *, uint32_t program, RenderError *);
void batch2d_destroy(Batch2D *); // program belongs to caller
bool batch2d_draw(Batch2D *, uint32_t texture, const void *packed_vertices, size_t count, int logical_width,
                  int logical_height, Viewport, RenderError *, BlendMode = BlendMode::alpha,
                  const Viewport *clip = nullptr);
} // namespace veingine
