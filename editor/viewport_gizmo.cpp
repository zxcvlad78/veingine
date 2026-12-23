#include "viewport_internal.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/ecs/component.hpp"
#include <float.h>
#include <math.h>
#include <string.h>

namespace veingine::editor {
using namespace viewport_detail;
namespace {
constexpr float gizmo_radius = 72.f, gizmo_hit_radius = 8.f, gizmo_center_fraction = .22f;
constexpr float gizmo_min_scale = .01f;
} // namespace
static scene::Vec3 axis_vector(unsigned axis) {
    return {float(axis == 0), float(axis == 1), float(axis == 2)};
}
static scene::Vec3 add_scaled(scene::Vec3 p, scene::Vec3 a, float amount) {
    return {p.x + a.x * amount, p.y + a.y * amount, p.z + a.z * amount};
}
static float vector_length(scene::Vec3 a) { return hypotf(hypotf(a.x, a.y), a.z); }
static bool parent_matrix(Viewport *v, const veingine::level::Document *doc,
                          const veingine::level::Object &object, scene::Matrix4 *out) {
    if (!object.parent) {
        return scene::transform_matrix(scene::Transform{}, out);
    }
    ecs::EcsEntity entity{};
    if (!veingine::level::document_entity(doc, object.parent, &entity))
        return false;
    const auto *global = static_cast<const scene::GlobalTransform *>(
        ecs::ecs_get_const(v->world, entity, v->ids.scene.global));
    if (!global || !scene::matrix_invertible(global->matrix))
        return false;
    *out = global->matrix;
    return true;
}
static bool gizmo_pose(Viewport *v, const veingine::level::Document *doc, veingine::level::ObjectId selected,
                       veingine::level::Object *object, scene::Matrix4 *parent) {
    if (!selected)
        return false;
    if (v->drag.active && v->drag.original.id == selected) {
        *object = v->drag.preview;
        *parent = v->drag.parent;
        return true;
    }
    return veingine::level::document_get(doc, selected, object) && parent_matrix(v, doc, *object, parent);
}
static bool projected_point(const Viewport *v, const renderer3d::Matrix4 &vp, scene::Vec3 p,
                            renderer3d::ScreenPoint3D *out) {
    const float w = float(v->target.width), h = float(v->target.height);
    return renderer3d::project3d(out, vp, vector(p), w, h) && out->depth >= -1 && out->depth <= 1 &&
           out->x >= -w && out->x <= 2 * w && out->y >= -h && out->y <= 2 * h;
}
static scene::Vec3 ndc(const Viewport *v, renderer3d::ScreenPoint3D p) {
    return {2 * p.x / v->target.width - 1, 1 - 2 * p.y / v->target.height, 0};
}
static void gizmo_segment(Viewport *v, renderer3d::Vertex3D *vertices, size_t *count,
                          const renderer3d::Matrix4 &vp, scene::Vec3 a, scene::Vec3 b, unsigned axis,
                          float from, float to, scene::Vec3 color) {
    renderer3d::ScreenPoint3D pa{}, pb{};
    if (!projected_point(v, vp, a, &pa) || !projected_point(v, vp, b, &pb))
        return;
    if (v->gizmo_count < gizmo_max_segments && hypotf(pb.x - pa.x, pb.y - pa.y) > .25f) {
        v->gizmo_segments[v->gizmo_count++] = {pa.x, pa.y, pb.x, pb.y, from, to, axis};
        line(vertices, count, ndc(v, pa), ndc(v, pb), color);
    }
}
bool viewport_detail::update_gizmo(Viewport *v, const veingine::level::Document *doc,
                         veingine::level::ObjectId selected, const renderer3d::Matrix4 &vp,
                         graphics::RenderError *error) {
    if (!v->gizmo_dirty)
        return true;
    v->gizmo_count = 0;
    renderer3d::Vertex3D vertices[gizmo_max_segments * 2 + 12]{}, preview[24]{};
    size_t count = 0, preview_count = 0;
    veingine::level::Object object{};
    scene::Matrix4 parent{};
    if (gizmo_pose(v, doc, selected, &object, &parent)) {
        const auto center = scene::transform_point(parent, object.transform.translation);
        renderer3d::ScreenPoint3D projected{};
        if (projected_point(v, vp, center, &projected) && projected.x >= 0 && projected.x < v->target.width &&
            projected.y >= 0 && projected.y < v->target.height) {
            const scene::Vec3 diff{center.x - v->view.eye.x, center.y - v->view.eye.y,
                                   center.z - v->view.eye.z};
            const scene::Vec3 forward{v->view.target.x - v->view.eye.x, v->view.target.y - v->view.eye.y,
                                      v->view.target.z - v->view.eye.z};
            const float distance =
                (diff.x * forward.x + diff.y * forward.y + diff.z * forward.z) / vector_length(forward);
            const float radius = 2 * distance * tanf(fov * .5f) * gizmo_radius / v->target.height;
            scene::Matrix4 basis = parent;
            bool valid_basis = isfinite(radius) && radius > 0;
            if (v->gizmo_mode != GizmoMode::translate) {
                scene::Transform rotation{};
                rotation.rotation = object.transform.rotation;
                scene::Matrix4 local{};
                valid_basis = valid_basis && scene::transform_matrix(rotation, &local) &&
                              scene::matrix_compose(parent, local, &basis);
            }
            scene::Vec3 axes[3]{};
            float local_length[3]{};
            for (unsigned a = 0; a < 3 && valid_basis; ++a) {
                const auto direction = scene::transform_vector(basis, axis_vector(a));
                const float length = vector_length(direction);
                valid_basis = isfinite(length) && length > 0;
                if (valid_basis) {
                    local_length[a] = radius / length;
                    axes[a] = add_scaled({}, direction, local_length[a]);
                    valid_basis = isfinite(local_length[a]) && local_length[a] > 0;
                }
            }
            const scene::Vec3 colors[]{rgb(v->colors.x), rgb(v->colors.y), rgb(v->colors.z)};
            for (unsigned a = 0; a < 3 && valid_basis; ++a) {
                const auto color = v->drag.active && v->drag.axis == a ? rgb(v->colors.selected) : colors[a];
                if (v->gizmo_mode == GizmoMode::rotate) {
                    const auto u = axes[(a + 1) % 3], w = axes[(a + 2) % 3];
                    auto ring = [&](float angle) {
                        return add_scaled(add_scaled(center, u, cosf(angle)), w, sinf(angle));
                    };
                    for (unsigned i = 0; i < gizmo_ring_segments; ++i) {
                        const float from = 2 * pi * i / gizmo_ring_segments,
                                    to = 2 * pi * (i + 1) / gizmo_ring_segments;
                        gizmo_segment(v, vertices, &count, vp, ring(from), ring(to), a, from, to, color);
                    }
                } else {
                    const float parameter = v->gizmo_mode == GizmoMode::translate ? local_length[a] : 1.f;
                    const auto endpoint = add_scaled(center, axes[a], 1);
                    gizmo_segment(v, vertices, &count, vp, add_scaled(center, axes[a], gizmo_center_fraction),
                                  endpoint, a, parameter * gizmo_center_fraction, parameter, color);
                    // Screen-space arrow / scale cap, not additional hit zones.
                    renderer3d::ScreenPoint3D end{};
                    if (projected_point(v, vp, endpoint, &end)) {
                        const float dx = end.x - projected.x, dy = end.y - projected.y,
                                    length = hypotf(dx, dy);
                        if (length > gizmo_hit_radius) {
                            const float ux = dx / length, uy = dy / length;
                            auto cap = [&](float along, float side) {
                                auto q = end;
                                q.x += along * ux - side * uy;
                                q.y += along * uy + side * ux;
                                return ndc(v, q);
                            };
                            const float half = gizmo_hit_radius * .5f;
                            if (v->gizmo_mode == GizmoMode::translate) {
                                line(vertices, &count, ndc(v, end), cap(-gizmo_hit_radius, half), color);
                                line(vertices, &count, ndc(v, end), cap(-gizmo_hit_radius, -half), color);
                            } else {
                                line(vertices, &count, cap(0, half), cap(0, -half), color);
                            }
                        }
                    }
                }
            }
        }
        // Preview the selected mesh's transformed bounds. The authored mesh and
        // all descendants remain untouched until the single veingine::level::Document commit.
        if (v->drag.active && v->drag.changed) {
            scene::Matrix4 local{}, world{};
            if (scene::transform_matrix(object.transform, &local) &&
                scene::matrix_compose(parent, local, &world)) {
                for (uint32_t i = 0; i < v->count; ++i) {
                    const auto &binding = v->bindings[i];
                    if (binding.id != selected)
                        continue;
                    const auto *mesh = binding.asset.generation
                                           ? static_cast<const renderer3d::Mesh3D *>(
                                                 assets::asset_get(v->assets, binding.asset, v->mesh_type))
                                           : nullptr;
                    renderer3d::Bounds3D box{};
                    if (mesh && mesh->has_bounds && renderer3d::bounds_transform(&box, mesh->bounds, world.values))
                        for (unsigned n = 0; n < 8; ++n)
                            for (unsigned axis = 0; axis < 3; ++axis)
                                if (!(n & (1u << axis)))
                                    line(preview, &preview_count, corner(box, n),
                                         corner(box, n | (1u << axis)), rgb(v->colors.selected));
                    break;
                }
            }
        }
    }
    if (!renderer3d::mesh_upload(&v->gizmo_mesh, vertices, count, 1, nullptr, 0,
                                 graphics::BufferUsage::stream, error) ||
        !renderer3d::mesh_upload(&v->preview_mesh, preview, preview_count, 1, nullptr, 0,
                                 graphics::BufferUsage::stream, error))
        return false;
    v->gizmo_dirty = false;
    return true;
}
void viewport_gizmo_mode(Viewport *v, GizmoMode mode) {
    if (!v || (mode != GizmoMode::translate && mode != GizmoMode::rotate && mode != GizmoMode::scale))
        return;
    if (v->gizmo_mode != mode) {
        v->gizmo_mode = mode;
        v->drag = {};
        v->gizmo_dirty = true;
    }
}
GizmoMode viewport_gizmo_current_mode(const Viewport *v) { return v ? v->gizmo_mode : GizmoMode::translate; }
bool viewport_gizmo_active(const Viewport *v) { return v && v->drag.active; }
bool viewport_gizmo_begin(Viewport *v, const veingine::level::Document *doc,
                          veingine::level::ObjectId selected, float x, float y) {
    if (!v || !doc || v->document != doc || v->world_generation != veingine::level::document_world_generation(doc) || !v->pick_valid || v->gizmo_dirty || v->drag.active ||
        selected != v->last_selected || v->revision != veingine::level::document_revision(doc) ||
        !isfinite(x) || !isfinite(y) || x < 0 || y < 0 || x >= v->target.width || y >= v->target.height)
        return false;
    const GizmoSegment *best{};
    float best_distance = gizmo_hit_radius * gizmo_hit_radius;
    for (unsigned i = 0; i < v->gizmo_count; ++i) {
        const auto &s = v->gizmo_segments[i];
        const float dx = s.bx - s.ax, dy = s.by - s.ay;
        const float len2 = dx * dx + dy * dy;
        const float t = fmaxf(0, fminf(1, ((x - s.ax) * dx + (y - s.ay) * dy) / len2));
        const float px = x - (s.ax + dx * t), py = y - (s.ay + dy * t);
        const float d2 = px * px + py * py;
        if (d2 < best_distance) {
            best_distance = d2;
            best = &s;
        }
    }
    if (!best)
        return false;
    GizmoDrag drag{};
    if (!veingine::level::document_get(doc, selected, &drag.original) ||
        !parent_matrix(v, doc, drag.original, &drag.parent))
        return false;
    drag.preview = drag.original;
    drag.revision = veingine::level::document_revision(doc);
    drag.start_x = x;
    drag.start_y = y;
    drag.dx = best->bx - best->ax;
    drag.dy = best->by - best->ay;
    drag.factor = (best->to - best->from) / (drag.dx * drag.dx + drag.dy * drag.dy);
    drag.axis = best->axis;
    drag.active = true;
    // If the subtree cannot be captured, retain the explicit wireframe-only
    // preview. The gesture can still commit through the usual veingine::level::Document API.
    veingine::level::preview_begin(v->preview, v->document, selected);
    v->drag = drag;
    v->gizmo_dirty = true;
    return true;
}
static scene::Quaternion quaternion_product(scene::Quaternion a, scene::Quaternion b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
bool viewport_gizmo_move(Viewport *v, const veingine::level::Document *doc, float x, float y) {
    if (!v || !doc || !v->drag.active || !isfinite(x) || !isfinite(y))
        return false;
    if (v->document != doc || veingine::level::document_revision(doc) != v->drag.revision) {
        v->drag = {};
        v->gizmo_dirty = true;
        return false;
    }
    auto &d = v->drag;
    const double amount = ((double(x) - d.start_x) * d.dx + (double(y) - d.start_y) * d.dy) * d.factor;
    if (!isfinite(amount) || fabs(amount) > FLT_MAX)
        return false;
    veingine::level::Object preview = d.original;
    auto &t = preview.transform;
    const auto axis = axis_vector(d.axis);
    if (v->gizmo_mode == GizmoMode::translate)
        t.translation = add_scaled(t.translation, axis, float(amount));
    else if (v->gizmo_mode == GizmoMode::scale) {
        const double factor = fmax(gizmo_min_scale, 1 + amount);
        float *value = d.axis == 0 ? &t.scale.x : d.axis == 1 ? &t.scale.y : &t.scale.z;
        const double scaled = *value * factor;
        if (!isfinite(scaled) || fabs(scaled) > FLT_MAX)
            return false;
        *value = float(scaled);
    } else {
        const double angle = remainder(amount, 2 * double(pi)) * .5;
        const float sine = float(sin(angle));
        t.rotation =
            quaternion_product(t.rotation, {axis.x * sine, axis.y * sine, axis.z * sine, float(cos(angle))});
    }
    scene::Matrix4 local{}, world{};
    if (!scene::transform_matrix(t, &local) || !scene::matrix_compose(d.parent, local, &world))
        return false;
    d.preview = preview;
    d.changed = memcmp(&t, &d.original.transform, sizeof(t)) != 0;
    v->gizmo_dirty = true;
    return true;
}
bool viewport_gizmo_end(Viewport *v, veingine::level::Document *doc, bool commit) {
    if (!v || !v->drag.active)
        return false;
    const auto drag = v->drag;
    v->drag = {};
    v->gizmo_dirty = true;
    if (!commit)
        return true;
    if (!doc || v->document != doc || drag.revision != veingine::level::document_revision(doc))
        return false;
    return !drag.changed || veingine::level::document_edit(doc, drag.preview);
}

} // namespace veingine::editor
