#pragma once
#include "render2d.hpp"
namespace veingine {
// Screen/world coordinates use positive X right and positive Y down.
struct Point2 {
    float x{}, y{};
};
struct Camera2D {
    Point2 center;
    Point2 viewport_center;
    float zoom, rotation;
};
struct Sprite {
    Point2 origin, size, pivot;
    float rotation; // radians clockwise on a screen with positive Y down
    Point2 uv_min, uv_max;
    float color[4];
};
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
struct SpriteBuffer {
    Vertex2D *vertices;
    size_t count, capacity;
};
// The caller owns memory. Six vertices per sprite; no allocation or partial append on failure.
bool sprite_emit(const Sprite &, const Camera2D *camera, Vertex2D out[6]);
bool sprite_push(SpriteBuffer *, const Sprite &, const Camera2D *camera);
void sprite_reset(SpriteBuffer *);
bool sprite_instance_emit(const Sprite &, const Camera2D *camera, SpriteInstance *);
bool sprite_instance_batch_create(SpriteInstanceBatch *, RenderError *);
void sprite_instance_batch_destroy(SpriteInstanceBatch *);
bool sprite_instance_batch_draw(SpriteInstanceBatch *, uint32_t texture, const SpriteInstance *, size_t count,
                                int logical_width, int logical_height, Viewport, BlendMode, RenderError *);
Point2 camera2d_project(const Camera2D &, Point2);
Point2 camera2d_unproject(const Camera2D &, Point2);
} // namespace veingine
