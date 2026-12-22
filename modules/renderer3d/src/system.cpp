#include "veingine/renderer3d/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/detail/error.hpp"
#include "veingine/graphics/detail/sort.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/scene/visibility.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::renderer3d {
struct MeshKey {
    uint32_t index;
    Mesh3D *mesh;
    Material3D material;
    uint32_t frame_a, frame_b;
    float frame_mix;
};
struct RenderScratch {
    uint32_t max;
    const assets::AssetServer *assets;
    assets::AssetTypeId mesh_type, texture_type;
    MeshKey *meshes;
    Instance3D *mesh_instances, *mesh_sorted;
    RenderStats stats;
};
ecs::EcsStatus render_register(ecs::EcsWorld *w, const scene::SceneComponents &scene, RenderComponents *out) {
    if (!w || !out || !scene::scene_components_valid(w, scene))
        return ecs::ECS_INVALID;
    RenderComponents ids{};
    ids.scene = scene;
    const ecs::EcsComponentDesc descs[]{
        {sizeof(Camera3D), alignof(Camera3D), ecs::ECS_ARCHETYPE},
        {sizeof(MeshRenderer), alignof(MeshRenderer), ecs::ECS_ARCHETYPE},
        {sizeof(DirectionalLight), alignof(DirectionalLight), ecs::ECS_ARCHETYPE}};
    ecs::EcsComponent *slots[]{&ids.camera, &ids.mesh, &ids.light};
    const scene::Transform identity{};
    for (unsigned i = 0; i < 3; ++i) {
        auto status = ecs::ecs_register(w, descs[i], slots[i]);
        if (status != ecs::ECS_OK)
            return status;
        status = ecs::ecs_require(w, *slots[i], scene.local, &identity);
        if (status != ecs::ECS_OK)
            return status;
    }
    *out = ids;
    return ecs::ECS_OK;
}
RenderScratch *render_create(uint32_t max, const assets::AssetServer *server, assets::AssetTypeId mesh_type,
                             assets::AssetTypeId texture_type) {
    if (!max || !server || !assets::asset_type_matches(server, mesh_type, mesh_asset_type_tag()) ||
        !assets::asset_type_matches(server, texture_type, graphics::texture_asset_type_tag()) ||
        size_t(max) > (SIZE_MAX - sizeof(RenderScratch)) / (sizeof(MeshKey) + 2 * sizeof(Instance3D)))
        return nullptr;
    auto *r = static_cast<RenderScratch *>(calloc(1, sizeof(RenderScratch)));
    if (!r)
        return nullptr;
    r->max = max;
    r->assets = server;
    r->mesh_type = mesh_type;
    r->texture_type = texture_type;
    r->stats.allocated_bytes =
        sizeof(RenderScratch) + size_t(max) * (sizeof(MeshKey) + 2 * sizeof(Instance3D));
    r->meshes = static_cast<MeshKey *>(malloc(size_t(max) * sizeof(MeshKey)));
    r->mesh_instances = static_cast<Instance3D *>(malloc(size_t(max) * sizeof(Instance3D)));
    r->mesh_sorted = static_cast<Instance3D *>(malloc(size_t(max) * sizeof(Instance3D)));
    if (!r->meshes || !r->mesh_instances || !r->mesh_sorted) {
        render_destroy(r);
        return nullptr;
    }
    return r;
}
void render_destroy(RenderScratch *r) {
    if (!r)
        return;
    free(r->meshes);
    free(r->mesh_instances);
    free(r->mesh_sorted);
    free(r);
}
RenderStats render_stats(const RenderScratch *r) { return r ? r->stats : RenderStats{}; }
namespace {
bool valid_components(const ecs::EcsWorld *w, const RenderComponents &ids) {
    const ecs::EcsComponent components[]{
        ids.scene.local, ids.scene.global, ids.scene.parent, ids.scene.visibility,
        ids.camera,      ids.mesh,         ids.light};
    for (size_t i = 0; i < sizeof(components) / sizeof(components[0]); ++i)
        for (size_t j = 0; j < i; ++j)
            if (components[i] == components[j])
                return false;
    return scene::scene_components_valid(w, ids.scene) &&
           ecs::ecs_component_matches(w, ids.camera,
                                      {sizeof(Camera3D), alignof(Camera3D), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.mesh,
                                      {sizeof(MeshRenderer), alignof(MeshRenderer), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(
               w, ids.light, {sizeof(DirectionalLight), alignof(DirectionalLight), ecs::ECS_ARCHETYPE});
}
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
bool valid(const MeshRenderer &m, const Mesh3D &mesh, const graphics::Texture *tex) {
    if (!mesh.vao || !mesh.layout_valid || m.frame_a >= mesh.frames || m.frame_b >= mesh.frames ||
        !isfinite(m.frame_mix) || m.frame_mix < 0 || m.frame_mix > 1 || (tex && (!tex->id || !mesh.textured)))
        return false;
    for (float c : m.tint)
        if (!isfinite(c))
            return false;
    if (m.has_bounds)
        for (unsigned i = 0; i < 3; ++i)
            if (!isfinite(m.bounds.min[i]) || !isfinite(m.bounds.max[i]) || m.bounds.min[i] > m.bounds.max[i])
                return false;
    return true;
}
int compare(const MeshKey &a, const MeshKey &b) {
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
bool render_draw(RenderScratch *r, ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsEntity camera,
                 ecs::EcsEntity light, const renderer3d::LitProgram &program,
                 const renderer3d::DirectionalShadow *shadow, graphics::RenderError *error) {
    if (!r || !w || !program.id || !valid_components(w, ids))
        return graphics::detail::render_fail(error, "invalid ECS 3D render");
    const auto *c = static_cast<const Camera3D *>(ecs::ecs_get_const(w, camera, ids.camera));
    const auto *cg =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w, camera, ids.scene.global));
    const auto *l = static_cast<const DirectionalLight *>(ecs::ecs_get_const(w, light, ids.light));
    const auto *lg =
        static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w, light, ids.scene.global));
    if (!c || !cg || !l || !lg || !scene::matrix_affine(cg->matrix) || !scene::matrix_affine(lg->matrix))
        return graphics::detail::render_fail(error, "missing ECS camera/light");
    auto eye = scene::transform_point(cg->matrix, {0, 0, 0}),
         target = scene::transform_point(cg->matrix, {0, 0, -1}),
         up = scene::transform_vector(cg->matrix, {0, 1, 0}),
         direction = scene::transform_vector(lg->matrix, {0, 0, 1});
    if (!finite(direction) || hypotf(hypotf(direction.x, direction.y), direction.z) <= 0)
        return graphics::detail::render_fail(error, "bad light direction");
    const DirectionalLightParams lighting{{direction.x, direction.y, direction.z},
                                          {l->color[0], l->color[1], l->color[2]},
                                          {l->ambient[0], l->ambient[1], l->ambient[2]}};
    const View3D view{vec(eye),  vec(target),   vec(up),     c->vertical_fov,
                      c->aspect, c->near_plane, c->far_plane};
    renderer3d::Matrix4 vp{};
    renderer3d::Frustum frustum{};
    if (!renderer3d::camera3d_matrix(&vp, view) || !renderer3d::frustum_create(&frustum, vp.values))
        return graphics::detail::render_fail(error, "invalid ECS camera 3D");
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(w, {&ids.mesh, 1}, {}, &query) != ecs::ECS_OK)
        return graphics::detail::render_fail(error, "mesh query");
    r->stats = {0, 0, 0, 0, r->stats.allocated_bytes};
    uint32_t count = 0;
    ecs::EcsBatch rows{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &rows)) == ecs::ECS_OK) {
        size_t ms{}, gs{};
        auto *meshes = static_cast<const MeshRenderer *>(ecs::ecs_batch_column(&rows, ids.mesh, &ms));
        auto *transforms =
            static_cast<const scene::GlobalTransform *>(ecs::ecs_batch_column(&rows, ids.scene.global, &gs));
        if (!meshes || !transforms || ms != sizeof(MeshRenderer) || gs != sizeof(scene::GlobalTransform))
            return graphics::detail::render_fail(error, "mesh missing global transform");
        for (uint32_t i = 0; i < rows.count; ++i) {
            const auto &m = meshes[i];
            const auto &mat = transforms[i].matrix;
            if (!scene::scene_visible(w, rows.entities[i], ids.scene)) {
                ++r->stats.culled;
                continue;
            }
            const auto *mesh =
                static_cast<const Mesh3D *>(assets::asset_get(r->assets, m.mesh, r->mesh_type));
            const auto *tex = m.albedo.generation ? static_cast<const graphics::Texture *>(assets::asset_get(
                                                        r->assets, m.albedo, r->texture_type))
                                                  : nullptr;
            if (!mesh || (m.albedo.generation && !tex)) {
                ++r->stats.unavailable;
                continue;
            }
            if (!valid(m, *mesh, tex) || !nonsingular(mat))
                return graphics::detail::render_fail(error, "invalid mesh component");
            if (m.has_bounds && !renderer3d::frustum_visible(frustum, m.bounds, mat.values)) {
                ++r->stats.culled;
                continue;
            }
            if (count == r->max)
                return graphics::detail::render_fail(error, "mesh render scratch limit");
            // Render pass owns backend mutation of mesh frame/instance caches; asset data remains pinned.
            r->meshes[count] = {count,
                                const_cast<Mesh3D *>(mesh),
                                {tex, {m.tint[0], m.tint[1], m.tint[2], m.tint[3]}},
                                m.frame_a,
                                m.frame_b,
                                m.frame_mix};
            memcpy(r->mesh_instances[count++].transform, mat.values, sizeof(mat.values));
        }
    }
    if (status != ecs::ECS_END)
        return graphics::detail::render_fail(error, "stale mesh query");
    const bool sorted = graphics::detail::sort(
        r->meshes, count, [](const MeshKey &a, const MeshKey &b) { return compare(a, b) < 0; });
    if (sorted)
        for (uint32_t i = 0; i < count; ++i)
            r->mesh_sorted[i] = r->mesh_instances[r->meshes[i].index];
    const auto *instances = sorted ? r->mesh_sorted : r->mesh_instances;
    scene::Matrix4 identity{};
    scene::transform_matrix(scene::Transform{}, &identity);
    for (uint32_t i = 0; i < count;) {
        const auto &m = r->meshes[i];
        uint32_t end = i + 1;
        while (end < count && !compare(m, r->meshes[end]))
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
} // namespace veingine::renderer3d
