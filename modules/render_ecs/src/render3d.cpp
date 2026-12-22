#include "internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/renderer3d/camera.hpp"
#include <math.h>
#include <string.h>
namespace veingine::render_ecs {
namespace {
bool finite(scene::Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
bool nonsingular(const scene::Matrix4 &m) {
    if (!scene::matrix_affine(m))
        return false;
    const auto *v = m.values;
    double det = double(v[0]) * (double(v[5]) * v[10] - double(v[6]) * v[9]) -
                 double(v[4]) * (double(v[1]) * v[10] - double(v[2]) * v[9]) +
                 double(v[8]) * (double(v[1]) * v[6] - double(v[2]) * v[5]);
    return isfinite(det) && det != 0;
}
bool valid(const MeshRenderer &m) {
    if (!m.mesh || !m.mesh->vao || !m.mesh->layout_valid || m.frame_a >= m.mesh->frames ||
        m.frame_b >= m.mesh->frames || !isfinite(m.frame_mix) || m.frame_mix < 0 || m.frame_mix > 1 ||
        (m.material.albedo && (!m.material.albedo->id || !m.mesh->textured)))
        return false;
    for (auto c : m.material.tint)
        if (!isfinite(c))
            return false;
    if (m.has_bounds)
        for (unsigned i = 0; i < 3; ++i)
            if (!isfinite(m.bounds.min[i]) || !isfinite(m.bounds.max[i]) || m.bounds.min[i] > m.bounds.max[i])
                return false;
    return true;
}
int compare(const MeshRenderer &a, const MeshRenderer &b) {
    if (a.mesh != b.mesh)
        return uintptr_t(a.mesh) < uintptr_t(b.mesh) ? -1 : 1;
    if (a.material.albedo != b.material.albedo)
        return uintptr_t(a.material.albedo) < uintptr_t(b.material.albedo) ? -1 : 1;
    for (unsigned i = 0; i < 4; ++i)
        if (a.material.tint[i] != b.material.tint[i])
            return a.material.tint[i] < b.material.tint[i] ? -1 : 1;
    if (a.frame_a != b.frame_a)
        return a.frame_a < b.frame_a ? -1 : 1;
    if (a.frame_b != b.frame_b)
        return a.frame_b < b.frame_b ? -1 : 1;
    if (a.frame_mix != b.frame_mix)
        return a.frame_mix < b.frame_mix ? -1 : 1;
    return 0;
}
renderer3d::Vec3 vec(scene::Vec3 v) { return {v.x, v.y, v.z}; }
} // namespace
bool render_3d(RenderScratch *r, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity camera,
               ecs::EcsEntity light, const renderer3d::LitProgram &program,
               const renderer3d::DirectionalShadow *shadow, graphics::RenderError *error) {
    if (!r || !w || !program.id)
        return detail::fail(error, "invalid ECS 3D render");
    const auto *c = static_cast<const Camera3D *>(ecs::ecs_get_const(w, camera, ids.camera3d));
    const auto *cg =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w, camera, ids.scene.global));
    const auto *l = static_cast<const DirectionalLight *>(ecs::ecs_get_const(w, light, ids.light));
    const auto *lg =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w, light, ids.scene.global));
    if (!c || !cg || !l || !lg || !scene::matrix_affine(cg->matrix) || !scene::matrix_affine(lg->matrix))
        return detail::fail(error, "missing ECS camera/light");
    auto eye = scene::transform_point(cg->matrix, {0, 0, 0}),
         target = scene::transform_point(cg->matrix, {0, 0, -1}),
         up = scene::transform_vector(cg->matrix, {0, 1, 0}),
         direction = scene::transform_vector(lg->matrix, {0, 0, 1});
    if (!finite(direction) || hypotf(hypotf(direction.x, direction.y), direction.z) <= 0)
        return detail::fail(error, "bad light direction");
    const renderer3d::DirectionalLight lighting{{direction.x, direction.y, direction.z},
                                                {l->color[0], l->color[1], l->color[2]},
                                                {l->ambient[0], l->ambient[1], l->ambient[2]}};
    const renderer3d::Camera3D view{vec(eye),  vec(target),   vec(up),     c->vertical_fov,
                                    c->aspect, c->near_plane, c->far_plane};
    renderer3d::Matrix4 vp{};
    renderer3d::Frustum frustum{};
    if (!renderer3d::camera3d_matrix(&vp, view) || !renderer3d::frustum_create(&frustum, vp.values))
        return detail::fail(error, "invalid ECS camera 3D");
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(w, {&ids.mesh, 1}, {}, &query) != ecs::ECS_OK)
        return detail::fail(error, "mesh query");
    r->stats = {0, 0, 0, r->stats.allocated_bytes};
    uint32_t count = 0;
    ecs::EcsBatch rows{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &rows)) == ecs::ECS_OK) {
        size_t ms{}, gs{};
        auto *meshes = static_cast<const MeshRenderer *>(ecs::ecs_batch_column(&rows, ids.mesh, &ms));
        auto *transforms =
            static_cast<const scene::GlobalTransform *>(ecs::ecs_batch_column(&rows, ids.scene.global, &gs));
        if (!meshes || !transforms || ms != sizeof(MeshRenderer) || gs != sizeof(scene::GlobalTransform))
            return detail::fail(error, "mesh missing global transform");
        for (uint32_t i = 0; i < rows.count; ++i) {
            const auto &m = meshes[i];
            const auto &mat = transforms[i].matrix;
            if (!detail::visible(w, rows.entities[i], ids)) {
                ++r->stats.culled;
                continue;
            }
            if (!valid(m) || !nonsingular(mat))
                return detail::fail(error, "invalid mesh component");
            if (m.has_bounds && !renderer3d::frustum_visible(frustum, m.bounds, mat.values)) {
                ++r->stats.culled;
                continue;
            }
            if (count == r->config.max_meshes)
                return detail::fail(error, "mesh render scratch limit");
            r->meshes[count] = {count, &m};
            memcpy(r->mesh_instances[count++].transform, mat.values, sizeof(mat.values));
        }
    }
    if (status != ecs::ECS_END)
        return detail::fail(error, "stale mesh query");
    const bool sorted = detail::sort(
        r->meshes, count, [](const MeshKey &a, const MeshKey &b) { return compare(*a.mesh, *b.mesh) < 0; });
    if (sorted)
        for (uint32_t i = 0; i < count; ++i)
            r->mesh_sorted[i] = r->mesh_instances[r->meshes[i].index];
    const auto *instances = sorted ? r->mesh_sorted : r->mesh_instances;
    scene::Matrix4 identity{};
    scene::transform_matrix(scene::Transform{}, &identity);
    for (uint32_t i = 0; i < count;) {
        const auto &m = *r->meshes[i].mesh;
        uint32_t end = i + 1;
        while (end < count && !compare(m, *r->meshes[end].mesh))
            ++end;
        if (!renderer3d::mesh_select_frames(m.mesh, m.frame_a, m.frame_b, error))
            return false;
        const bool instanced = end - i > 1;
        if (instanced && !renderer3d::mesh_upload_instances(m.mesh, instances + i, end - i,
                                                            graphics::BufferUsage::stream, error))
            return false;
        if (!renderer3d::lit_draw(program, *m.mesh, m.material, lighting, shadow, vp.values,
                                  instanced ? identity.values : instances[i].transform, m.frame_mix,
                                  instanced, error))
            return false;
        ++r->stats.draw_calls;
        r->stats.submitted += end - i;
        i = end;
    }
    return true;
}
} // namespace veingine::render_ecs
