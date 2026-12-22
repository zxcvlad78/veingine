#pragma once
#include "veingine/renderer2d/batch.hpp"
#include "veingine/renderer2d/camera.hpp"

namespace veingine::renderer2d {

struct Sprite {
    Point2 origin, size, pivot;
    float rotation; // radians clockwise on a screen with positive Y down
    Point2 uv_min, uv_max;
    float color[4];
};
struct SpriteBuffer {
    Vertex2D *vertices;
    size_t count, capacity;
};
// The caller owns memory. Six vertices per sprite; no allocation or partial append on failure.
bool sprite_emit(const Sprite &, const Camera2D *camera, Vertex2D out[6]);
bool sprite_push(SpriteBuffer *, const Sprite &, const Camera2D *camera);
void sprite_reset(SpriteBuffer *);

} // namespace veingine::renderer2d
