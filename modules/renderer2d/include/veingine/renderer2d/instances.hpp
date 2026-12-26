#pragma once
#include "veingine/renderer2d/sprite.hpp"

namespace veingine::renderer2d {

// Affine sprite instance: one compact record instead of six expanded vertices.
struct SpriteInstance {
    Point2 origin, axis_x, axis_y, uv_min, uv_max;
    float color[4];
};
// Explicit byte index budget, also bounded by actual GL fragment/combined
// texture unit limits at creation. Zero count means no slot stream/program.
inline constexpr uint32_t max_sprite_texture_slots=uint32_t(UINT8_MAX)+1;
struct SpriteTextureSlots {
    uint32_t program{},vbo{},count{};
    int viewport_uniform{},texture_uniform{};
    size_t capacity{};
};
struct SpriteInstanceBatch {
    uint32_t vao{}, vbo{}, program{};
    int viewport_uniform{}, texture_uniform{};
    size_t capacity{};
    SpriteTextureSlots slots{};
};
bool sprite_instance_emit(const Sprite &, const View2D *camera, SpriteInstance *);
// One texture (default) retains the original program and payload stream.
// More than one opts into an additional slot program/byte GPU stream.
bool sprite_instance_batch_create(SpriteInstanceBatch *, graphics::RenderError *,uint32_t texture_slots=1);
void sprite_instance_batch_destroy(SpriteInstanceBatch *);
// Same raster/target state contract as batch2d_draw.
bool sprite_instance_batch_draw(SpriteInstanceBatch *, uint32_t texture, const SpriteInstance *, size_t count,
                                int logical_width, int logical_height, graphics::Viewport, BlendMode,
                                graphics::RenderError *);
// Draw strictly in supplied instance order with one texture slot per
// instance; all textures are borrowed GL2D handles for this draw only.
// Extra touched units use texture-owned sampling; active unit returns to 0.
bool sprite_instance_batch_draw_slots(SpriteInstanceBatch *, const uint32_t *textures,uint32_t texture_count,
    const SpriteInstance *,const uint8_t *slots,size_t count,int logical_width,int logical_height,
    graphics::Viewport,BlendMode,graphics::RenderError *);

} // namespace veingine::renderer2d
