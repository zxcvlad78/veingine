#include "veingine/renderer2d/sprite.hpp"
#include "veingine/renderer2d/instances.hpp"
#include <math.h>
namespace veingine::renderer2d {

static bool finite(Point2 p) { return isfinite(p.x) && isfinite(p.y); }
static Point2 rotate(Point2 p, float c, float s) { return {c * p.x - s * p.y, s * p.x + c * p.y}; }
Point2 camera2d_project(const View2D &c, Point2 p) {
    const auto q = rotate({p.x - c.center.x, p.y - c.center.y}, cosf(c.rotation), -sinf(c.rotation));
    return {c.viewport_center.x + q.x * c.zoom, c.viewport_center.y + q.y * c.zoom};
}
Point2 camera2d_unproject(const View2D &c, Point2 p) {
    const auto q = rotate({(p.x - c.viewport_center.x) / c.zoom, (p.y - c.viewport_center.y) / c.zoom},
                          cosf(c.rotation), sinf(c.rotation));
    return {c.center.x + q.x, c.center.y + q.y};
}
static bool valid_sprite(const Sprite &sprite, const View2D *camera) {
    if (!finite(sprite.origin) || !finite(sprite.size) || !finite(sprite.pivot) || !finite(sprite.uv_min) ||
        !finite(sprite.uv_max) || sprite.size.x < 0 || sprite.size.y < 0 || !isfinite(sprite.rotation))
        return false;
    for (float c : sprite.color)
        if (!isfinite(c) || c < 0 || c > 1)
            return false;
    if (camera && (!finite(camera->center) || !finite(camera->viewport_center) ||
                   !isfinite(camera->rotation) || !isfinite(camera->zoom) || camera->zoom <= 0))
        return false;
    return true;
}
bool sprite_emit(const Sprite &sprite, const View2D *camera, Vertex2D out[6]) {
    if (!out)
        return false;
    SpriteInstance instance{};
    if (!sprite_instance_emit(sprite, camera, &instance))
        return false;
    const Point2 p[] = {instance.origin,
                        {instance.origin.x + instance.axis_x.x, instance.origin.y + instance.axis_x.y},
                        {instance.origin.x + instance.axis_x.x + instance.axis_y.x,
                         instance.origin.y + instance.axis_x.y + instance.axis_y.y},
                        {instance.origin.x + instance.axis_y.x, instance.origin.y + instance.axis_y.y}};
    const Point2 uv[] = {instance.uv_min,
                         {instance.uv_max.x, instance.uv_min.y},
                         instance.uv_max,
                         {instance.uv_min.x, instance.uv_max.y}};
    constexpr unsigned indices[] = {0, 1, 2, 0, 2, 3};
    for (unsigned i = 0; i < 6; ++i) {
        const auto j = indices[i];
        out[i] = {{p[j].x, p[j].y},
                  {uv[j].x, uv[j].y},
                  {instance.color[0], instance.color[1], instance.color[2], instance.color[3]}};
    }
    return true;
}
bool sprite_instance_emit(const Sprite &s, const View2D *camera, SpriteInstance *out) {
    if (!out || !valid_sprite(s, camera))
        return false;
    const Point2 offset{s.pivot.x * s.size.x, s.pivot.y * s.size.y};
    const float c = cosf(s.rotation), r = sinf(s.rotation);
    const auto rotated = rotate({-offset.x, -offset.y}, c, r);
    SpriteInstance instance{{s.origin.x + offset.x + rotated.x, s.origin.y + offset.y + rotated.y},
                            {s.size.x * c, s.size.x * r},
                            {-s.size.y * r, s.size.y * c},
                            s.uv_min,
                            s.uv_max,
                            {s.color[0], s.color[1], s.color[2], s.color[3]}};
    if (camera) {
        const float cc = cosf(camera->rotation), cr = -sinf(camera->rotation);
        const auto origin =
            rotate({instance.origin.x - camera->center.x, instance.origin.y - camera->center.y}, cc, cr);
        const auto x = rotate(instance.axis_x, cc, cr), y = rotate(instance.axis_y, cc, cr);
        instance.origin = {camera->viewport_center.x + origin.x * camera->zoom,
                           camera->viewport_center.y + origin.y * camera->zoom};
        instance.axis_x = {x.x * camera->zoom, x.y * camera->zoom};
        instance.axis_y = {y.x * camera->zoom, y.y * camera->zoom};
    }
    const Point2 end{instance.origin.x + instance.axis_x.x + instance.axis_y.x,
                     instance.origin.y + instance.axis_x.y + instance.axis_y.y};
    if (!finite(instance.origin) || !finite(instance.axis_x) || !finite(instance.axis_y) || !finite(end) ||
        !finite({instance.origin.x + instance.axis_x.x, instance.origin.y + instance.axis_x.y}) ||
        !finite({instance.origin.x + instance.axis_y.x, instance.origin.y + instance.axis_y.y}))
        return false;
    *out = instance;
    return true;
}
bool sprite_push(SpriteBuffer *b, const Sprite &s, const View2D *camera) {
    if (!b || !b->vertices || b->count > b->capacity || b->capacity - b->count < 6 ||
        b->count > size_t(PTRDIFF_MAX) / sizeof(Vertex2D) - 6)
        return false;
    if (!sprite_emit(s, camera, b->vertices + b->count))
        return false;
    b->count += 6;
    return true;
}
void sprite_reset(SpriteBuffer *b) {
    if (b)
        b->count = 0;
}
} // namespace veingine::renderer2d
