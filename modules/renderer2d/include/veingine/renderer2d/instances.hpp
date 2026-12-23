#pragma once
#include "veingine/renderer2d/sprite.hpp"

namespace veingine::renderer2d {

// Affine sprite instance: one compact record instead of six expanded vertices.
struct SpriteInstance {
    Point2 origin, axis_x, axis_y, uv_min, uv_max;
    float color[4];
};
struct SpriteInstanceBatch {
    uint32_t vao{}, vbo{}, program{};
    int viewport_uniform{}, texture_uniform{};
    size_t capacity{};
};
bool sprite_instance_emit(const Sprite &, const View2D *camera, SpriteInstance *);
bool sprite_instance_batch_create(SpriteInstanceBatch *, graphics::RenderError *);
void sprite_instance_batch_destroy(SpriteInstanceBatch *);
// Same raster/target state contract as batch2d_draw.
bool sprite_instance_batch_draw(SpriteInstanceBatch *, uint32_t texture, const SpriteInstance *, size_t count,
                                int logical_width, int logical_height, graphics::Viewport, BlendMode,
                                graphics::RenderError *);

} // namespace veingine::renderer2d
