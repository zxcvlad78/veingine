#include "viewport_internal.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>

namespace veingine::editor {
using namespace viewport_detail;
namespace {
constexpr float pick_radius = 10.f, marker_radius = 5.f, selected_radius = 8.f;
} // namespace
bool viewport_detail::update_markers(Viewport *v, const renderer3d::Matrix4 &vp, veingine::level::ObjectId selected,
                           graphics::RenderError *error) {
    if (!v->markers_dirty && selected == v->last_selected)
        return true;
    const float width = float(v->target.width), height = float(v->target.height);
    uint32_t count = 0;
    size_t vertices = 0, outline_count = 0;
    renderer3d::Vertex3D outline_vertices[24]{};
    v->bounds_count = 0;
    for (uint32_t i = 0; i < v->count; ++i) {
        const auto &b = v->bindings[i];
        const auto *g = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_get_const(v->world, b.entity, v->ids.scene.global));
        const bool active = b.id == selected;
        const auto *mesh =
            b.asset.generation
                ? static_cast<const renderer3d::Mesh3D *>(assets::asset_get(v->assets, b.asset, v->mesh_type))
                : nullptr;
        renderer3d::Bounds3D box{};
        if (g && mesh && mesh->has_bounds && b.transform_valid && renderer3d::bounds_transform(&box, mesh->bounds, g->matrix.values)) {
            v->bounds[v->bounds_count++] = {b.id, box};
            if (active) {
                for (unsigned i = 0; i < 8; ++i)
                    for (unsigned axis = 0; axis < 3; ++axis)
                        if (!(i & (1u << axis)))
                            line(outline_vertices, &outline_count, corner(box, i),
                                 corner(box, i | (1u << axis)), rgb(v->colors.selected));
            }
        }
        renderer3d::ScreenPoint3D p{};
        if (!g ||
            !renderer3d::project3d(&p, vp, vector(scene::transform_point(g->matrix, {0, 0, 0})), width,
                                   height) ||
            p.depth < -1 || p.depth > 1 || p.x < 0 || p.y < 0 || p.x >= width || p.y >= height)
            continue;
        v->markers[count++] = {b.id, p.x, p.y, p.depth};
        const float radius = active ? selected_radius : marker_radius;
        const float x = 2 * p.x / width - 1, y = 1 - 2 * p.y / height;
        const float dx = 2 * radius / width, dy = 2 * radius / height;
        const scene::Vec3 color = rgb(active      ? v->colors.selected
                                      : b.path[0] ? v->colors.mesh_marker
                                                  : v->colors.empty_marker);
        line(v->marker_vertices, &vertices, {x - dx, y, 0}, {x + dx, y, 0}, color);
        line(v->marker_vertices, &vertices, {x, y - dy, 0}, {x, y + dy, 0}, color);
    }
    if (!renderer3d::mesh_upload(&v->marker_mesh, v->marker_vertices, vertices, 1, nullptr, 0,
                                 graphics::BufferUsage::stream, error) ||
        !renderer3d::mesh_upload(&v->outline, outline_vertices, outline_count, 1, nullptr, 0,
                                 graphics::BufferUsage::stream, error))
        return false;
    v->marker_count = count;
    v->stats.markers = count;
    v->last_selected = selected;
    v->markers_dirty = false;
    return true;
}
veingine::level::ObjectId viewport_pick(const Viewport *v, float x, float y) {
    if (!v || !v->document || v->world_generation != veingine::level::document_world_generation(v->document) ||
        !v->pick_valid || !isfinite(x) || !isfinite(y) || x < 0 || y < 0 || x >= v->target.width ||
        y >= v->target.height)
        return 0;
    veingine::level::ObjectId result = 0;
    float best = pick_radius * pick_radius, best_depth = 1;
    for (uint32_t i = 0; i < v->marker_count; ++i) {
        const auto &m = v->markers[i];
        const float dx = m.x - x, dy = m.y - y, d = dx * dx + dy * dy;
        if (d < best || (d == best && (!result || m.depth < best_depth))) {
            best = d;
            best_depth = m.depth;
            result = m.id;
        }
    }
    if (result)
        return result;
    renderer3d::Ray3D ray{};
    if (!renderer3d::camera3d_ray(&ray, v->view, x, y, v->target.width, v->target.height))
        return 0;
    const auto &view = v->view;
    const double fx = double(view.target.x) - view.eye.x, fy = double(view.target.y) - view.eye.y,
                 fz = double(view.target.z) - view.eye.z;
    const double forward_dot = (fx * ray.direction.x + fy * ray.direction.y + fz * ray.direction.z) /
                               sqrt(fx * fx + fy * fy + fz * fz);
    if (!(forward_dot > 0))
        return 0;
    double closest = view.far_plane / forward_dot;
    for (uint32_t i = 0; i < v->bounds_count; ++i) {
        double t{};
        if (renderer3d::ray_bounds_intersect(ray, v->bounds[i].box, view.near_plane / forward_dot, closest, &t) &&
            (t < closest || !result)) {
            closest = t;
            result = v->bounds[i].id;
        }
    }
    return result;
}

} // namespace veingine::editor
