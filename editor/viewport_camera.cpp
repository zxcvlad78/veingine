#include "viewport_internal.hpp"
#include "veingine/ecs/component.hpp"
#include <float.h>
#include <math.h>

namespace veingine::editor {
using namespace viewport_detail;
namespace {
constexpr float orbit_sensitivity = .008f, zoom_sensitivity = .15f;
constexpr float min_radius = .2f, max_radius = 500.f;
constexpr float near_plane = .05f, far_plane = 2000.f;
} // namespace
namespace viewport_detail {
scene::Quaternion orbit_rotation(float yaw, float elevation) {
    float cy = cosf(yaw * .5f), sy = sinf(yaw * .5f), cp = cosf(elevation * .5f), sp = -sinf(elevation * .5f);
    return {cy * sp, sy * cp, -sy * sp, cy * cp};
}
bool set_root_transform(ecs::EcsWorld *world, const scene::SceneComponents &scene_ids,
                               ecs::EcsEntity e, const scene::Transform &t) {
    scene::GlobalTransform global{};
    return scene::transform_matrix(t, &global.matrix) &&
           ecs::ecs_set(world, e, scene_ids.local, &t) == ecs::ECS_OK &&
           ecs::ecs_set(world, e, scene_ids.global, &global) == ecs::ECS_OK;
}
bool update_camera(Viewport *v, graphics::RenderError *error) {
    if (!v->camera_dirty)
        return true;
    scene::Transform t{};
    const float c = cosf(v->elevation);
    t.translation = {v->pivot.x + v->radius * sinf(v->yaw) * c, v->pivot.y + v->radius * sinf(v->elevation),
                     v->pivot.z + v->radius * cosf(v->yaw) * c};
    t.rotation = orbit_rotation(v->yaw, v->elevation);
    const renderer3d::Camera3D camera{fov, float(v->target.width) / float(v->target.height), near_plane,
                                      far_plane};
    if (ecs::ecs_set(v->world, v->camera, v->ids.camera, &camera) != ecs::ECS_OK ||
        !set_root_transform(v->world, v->ids.scene, v->camera, t))
        return fail(error, "runtime camera update failed");
    v->camera_dirty = false;
    v->markers_dirty = v->gizmo_dirty = true;
    return true;
}
bool view_matrix(Viewport *v, renderer3d::Matrix4 *out) {
    const auto *c =
        static_cast<const renderer3d::Camera3D *>(ecs::ecs_get_const(v->world, v->camera, v->ids.camera));
    const auto *g = static_cast<const scene::GlobalTransform *>(
        ecs::ecs_get_const(v->world, v->camera, v->ids.scene.global));
    if (!c || !g)
        return false;
    const renderer3d::View3D view{vector(scene::transform_point(g->matrix, {0, 0, 0})),
                                  vector(scene::transform_point(g->matrix, {0, 0, -1})),
                                  vector(scene::transform_vector(g->matrix, {0, 1, 0})),
                                  c->vertical_fov,
                                  c->aspect,
                                  c->near_plane,
                                  c->far_plane};
    v->view = view;
    return renderer3d::camera3d_matrix(out, view);
}
} // namespace viewport_detail

void viewport_orbit(Viewport *v, float dx, float dy) {
    if (!v || v->drag.active || !isfinite(dx) || !isfinite(dy) || (!dx && !dy))
        return;
    v->yaw = float(remainder(double(v->yaw) - double(dx) * orbit_sensitivity, 2 * double(pi)));
    const float limit = pi * .5f - .01f;
    v->elevation = float(fmax(-limit, fmin(limit, double(v->elevation) + double(dy) * orbit_sensitivity)));
    v->camera_dirty = true;
}
static bool camera_pivot_ok(scene::Vec3 p) {
    constexpr float precision_limit = min_radius / (4 * FLT_EPSILON);
    return isfinite(p.x) && isfinite(p.y) && isfinite(p.z) && fabsf(p.x) <= precision_limit &&
           fabsf(p.y) <= precision_limit && fabsf(p.z) <= precision_limit;
}
void viewport_pan(Viewport *v, float dx, float dy) {
    if (!v || v->drag.active || v->target.height <= 0 || !isfinite(dx) || !isfinite(dy) || (!dx && !dy))
        return;
    const float scale = 2 * v->radius * tanf(fov * .5f) / v->target.height;
    const float sy = sinf(v->yaw), cy = cosf(v->yaw), se = sinf(v->elevation), ce = cosf(v->elevation);
    const scene::Vec3 p{v->pivot.x + (-dx * cy - dy * sy * se) * scale, v->pivot.y + dy * ce * scale,
                        v->pivot.z + (dx * sy - dy * cy * se) * scale};
    if (camera_pivot_ok(p)) {
        v->pivot = p;
        v->camera_dirty = true;
    }
}
void viewport_zoom(Viewport *v, float wheel) {
    if (!v || v->drag.active || !isfinite(wheel) || !wheel)
        return;
    const double exponent = fmax(-20, fmin(20, -double(wheel) * zoom_sensitivity));
    const float radius = float(fmax(min_radius, fmin(max_radius, v->radius * exp(exponent))));
    if (radius != v->radius) {
        v->radius = radius;
        v->camera_dirty = true;
    }
}
bool viewport_focus(Viewport *v, veingine::level::Document *doc, veingine::level::ObjectId id) {
    if (!v || v->drag.active || v->document != doc || !doc ||
        v->world_generation != veingine::level::document_world_generation(doc) || !id)
        return false;
    ecs::EcsEntity e{};
    if (!veingine::level::document_entity(doc, id, &e))
        return false;
    const auto *g =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(v->world, e, v->ids.scene.global));
    if (!g || !scene::matrix_affine(g->matrix))
        return false;
    const auto pivot = scene::transform_point(g->matrix, {0, 0, 0});
    if (!camera_pivot_ok(pivot))
        return false;
    v->pivot = pivot;
    v->camera_dirty = true;
    return true;
}

} // namespace veingine::editor
