#include "viewport.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/system.hpp"
#include <GL/glew.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::editor {
namespace {
// Editor navigation/overlay defaults, not simulation data.
constexpr float pi = 3.14159265358979323846f;
constexpr float orbit_sensitivity = .008f, zoom_sensitivity = .15f;
constexpr float min_radius = .2f, max_radius = 500.f, initial_radius = 8.f;
constexpr float fov = pi / 3.f, near_plane = .05f, far_plane = 2000.f;
constexpr float pick_radius = 10.f, marker_radius = 5.f, selected_radius = 8.f;
constexpr unsigned grid_cells = 10;
constexpr float grid_step = 1.f;
constexpr uint32_t pump_budget = 4;
constexpr size_t source_budget = 16 * 1024 * 1024, payload_budget = 128 * 1024 * 1024;
struct Binding {
    ObjectId id;
    ecs::EcsEntity entity;
    char path[sizeof(Object::mesh)];
    assets::AssetHandle asset;
    assets::AssetStatus request;
    bool transform_valid;
};
// The native renderer still receives Mesh3D at offset zero. Bounds are
// editor-only metadata obtained once from the already validated source.
struct Bounds {
    scene::Vec3 lo, hi;
};
struct DecodedMesh {
    void *native;
    Bounds bounds;
};
struct EditorMesh {
    renderer3d::Mesh3D native;
    Bounds bounds;
};
static_assert(offsetof(EditorMesh, native) == 0);
struct PickBounds {
    ObjectId id;
    Bounds box;
};
void extend(Bounds &box, scene::Vec3 p) {
    box.lo = {fminf(box.lo.x, p.x), fminf(box.lo.y, p.y), fminf(box.lo.z, p.z)};
    box.hi = {fmaxf(box.hi.x, p.x), fmaxf(box.hi.y, p.y), fmaxf(box.hi.z, p.z)};
}
Bounds empty_bounds() { return {{FLT_MAX, FLT_MAX, FLT_MAX}, {-FLT_MAX, -FLT_MAX, -FLT_MAX}}; }
assets::AssetError decode_mesh(const assets::AssetInput &in, assets::AssetArena *arena, void *u, void **out) {
    const auto native = renderer3d::mesh_asset_loader(static_cast<renderer3d::MeshAssetSettings *>(u));
    void *decoded{};
    const auto result = native.decode(in, arena, native.user, &decoded);
    if (result.status != assets::ASSET_OK)
        return result;
    auto *d =
        static_cast<DecodedMesh *>(assets::asset_allocate(arena, sizeof(DecodedMesh), alignof(DecodedMesh)));
    if (!d)
        return {assets::asset_allocation_status(arena), 0};
    // Native decode verified the entire length, layout, counts and finite scalar values.
    const size_t count = size_t(assets::read_u32_le(in.bytes)) * assets::read_u32_le(in.bytes + 4);
    const size_t stride = assets::read_u32_le(in.bytes + 12) ? sizeof(renderer3d::TexturedVertex3D)
                                                             : sizeof(renderer3d::Vertex3D);
    Bounds box = empty_bounds();
    const uint8_t *p = in.bytes + 16;
    for (size_t i = 0; i < count; ++i, p += stride)
        extend(box, {assets::read_f32_le(p), assets::read_f32_le(p + 4), assets::read_f32_le(p + 8)});
    *d = {decoded, box};
    *out = d;
    return result;
}
assets::AssetError finalize_mesh(const void *data, assets::AssetArena *arena, void *u, void **out) {
    const auto native = renderer3d::mesh_asset_loader(static_cast<renderer3d::MeshAssetSettings *>(u));
    const auto &d = *static_cast<const DecodedMesh *>(data);
    auto *m =
        static_cast<EditorMesh *>(assets::asset_allocate(arena, sizeof(EditorMesh), alignof(EditorMesh)));
    if (!m)
        return {assets::asset_allocation_status(arena), 0};
    *m = {};
    m->bounds = d.bounds;
    *out = m;
    void *payload{};
    const auto status = native.finalize(d.native, arena, native.user, &payload);
    if (payload) {
        auto *mesh = static_cast<renderer3d::Mesh3D *>(payload);
        m->native = *mesh;
        // Transfer owned GL handles; the arena retains the now-empty native scratch.
        *mesh = {};
    }
    return status;
}
void destroy_mesh(void *data, void *) { renderer3d::mesh_destroy(&static_cast<EditorMesh *>(data)->native); }
assets::AssetLoader editor_mesh_loader(renderer3d::MeshAssetSettings *settings) {
    return {decode_mesh, finalize_mesh, destroy_mesh, settings, renderer3d::mesh_asset_type_tag()};
}
scene::Vec3 corner(const Bounds &b, unsigned i) {
    return {i & 1 ? b.hi.x : b.lo.x, i & 2 ? b.hi.y : b.lo.y, i & 4 ? b.hi.z : b.lo.z};
}
bool world_bounds(const scene::Matrix4 &m, const Bounds &local, Bounds *out) {
    if (!scene::matrix_affine(m))
        return false;
    Bounds b = empty_bounds();
    for (unsigned i = 0; i < 8; ++i) {
        const auto p = scene::transform_point(m, corner(local, i));
        if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z))
            return false;
        extend(b, p);
    }
    *out = b;
    return true;
}
bool ray_box(const renderer3d::Ray3D &ray, const Bounds &box, double min_t, double max_t, double *distance) {
    const float o[]{ray.origin.x, ray.origin.y, ray.origin.z};
    const float d[]{ray.direction.x, ray.direction.y, ray.direction.z};
    const float lo[]{box.lo.x, box.lo.y, box.lo.z};
    const float hi[]{box.hi.x, box.hi.y, box.hi.z};
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (d[axis] == 0) {
            if (o[axis] < lo[axis] || o[axis] > hi[axis])
                return false;
            continue;
        }
        const double a = (double(lo[axis]) - o[axis]) / d[axis], b = (double(hi[axis]) - o[axis]) / d[axis];
        min_t = fmax(min_t, fmin(a, b));
        max_t = fmin(max_t, fmax(a, b));
        if (min_t > max_t)
            return false;
    }
    *distance = min_t;
    return true;
}
struct ViewColors {
    ui::UiColor background, grid, x, y, z, mesh_marker, empty_marker, selected;
};
scene::Vec3 rgb(ui::UiColor c) { return {c.r, c.g, c.b}; }
struct Marker {
    ObjectId id;
    float x, y, depth;
};
bool fail(graphics::RenderError *error, const char *description) {
    if (error)
        snprintf(error->message, sizeof(error->message), "%s", description);
    return false;
}
bool gl_check(graphics::RenderError *error, const char *description) {
    GLenum code = glGetError();
    if (code == GL_NO_ERROR)
        return true;
    if (error)
        snprintf(error->message, sizeof(error->message), "%s (OpenGL 0x%x)", description, unsigned(code));
    while (code != GL_CONTEXT_LOST && (code = glGetError()) != GL_NO_ERROR) {
    }
    return false;
}
scene::Quaternion orbit_rotation(float yaw, float elevation) {
    float cy = cosf(yaw * .5f), sy = sinf(yaw * .5f), cp = cosf(elevation * .5f), sp = -sinf(elevation * .5f);
    return {cy * sp, sy * cp, -sy * sp, cy * cp};
}
renderer3d::Vec3 vector(scene::Vec3 p) { return {p.x, p.y, p.z}; }
renderer3d::Vertex3D line_vertex(float x, float y, float z, float r, float g, float b) {
    return {{x, y, z}, {r, g, b}, {0, 0, 0}};
}
void line(renderer3d::Vertex3D *vertices, size_t *count, scene::Vec3 a, scene::Vec3 b, scene::Vec3 color) {
    vertices[(*count)++] = line_vertex(a.x, a.y, a.z, color.x, color.y, color.z);
    vertices[(*count)++] = line_vertex(b.x, b.y, b.z, color.x, color.y, color.z);
}
bool grid_upload(renderer3d::Mesh3D *grid, const ViewColors &colors, graphics::RenderError *error) {
    renderer3d::Vertex3D vertices[(2 * grid_cells + 1) * 4 + 6]{};
    size_t count = 0;
    const float extent = grid_cells * grid_step;
    for (int i = -int(grid_cells); i <= int(grid_cells); ++i) {
        if (!i)
            continue;
        const float k = float(i) * grid_step;
        line(vertices, &count, {-extent, 0, k}, {extent, 0, k}, rgb(colors.grid));
        line(vertices, &count, {k, 0, -extent}, {k, 0, extent}, rgb(colors.grid));
    }
    line(vertices, &count, {-extent, 0, 0}, {extent, 0, 0}, rgb(colors.x));
    line(vertices, &count, {0, 0, -extent}, {0, 0, extent}, rgb(colors.z));
    line(vertices, &count, {0, 0, 0}, {0, extent, 0}, rgb(colors.y));
    return renderer3d::mesh_upload(grid, vertices, count, 1, nullptr, 0, graphics::BufferUsage::immutable,
                                   error);
}
} // namespace

struct Viewport {
    uint32_t max{}, count{}, marker_count{}, bounds_count{};
    Binding *bindings{}, *next{};
    Marker *markers{};
    PickBounds *bounds{};
    renderer3d::View3D view{};
    renderer3d::Vertex3D *marker_vertices{};
    assets::AssetServer *assets{};
    assets::AssetTypeId mesh_type{}, texture_type{};
    renderer3d::MeshAssetSettings mesh_settings{graphics::BufferUsage::immutable};
    graphics::TextureAssetSettings texture_settings{graphics::TextureFormat::rgba8,
                                                    graphics::TextureFilter::linear};
    renderer3d::RenderScratch *render{};
    ecs::EcsWorld *world{};
    Document *document{};
    renderer3d::RenderComponents ids{};
    ecs::EcsEntity camera{}, light{};
    graphics::RenderTarget target{};
    renderer3d::LitProgram lit{};
    renderer3d::Mesh3D grid{}, marker_mesh{}, outline{};
    uint32_t line_program{};
    GLint line_view{-1};
    uint64_t revision{};
    ObjectId last_selected{};
    scene::Vec3 pivot{};
    float yaw{.65f}, elevation{.45f}, radius{initial_radius};
    bool synced{}, camera_dirty{true}, markers_dirty{true}, pick_valid{};
    ViewportStats stats{};
    ViewColors colors{};
    bool theme_set{}, grid_dirty{true};
};

static void release_binding(Viewport *v, Binding &b) {
    if (b.asset.generation)
        assets::asset_release(v->assets, b.asset);
    b.asset = {};
}
static void release_all(Viewport *v) {
    for (uint32_t i = 0; i < v->count; ++i)
        release_binding(v, v->bindings[i]);
    v->count = 0;
}
Viewport *viewport_create(const char *asset_root, uint32_t max_objects, graphics::RenderError *error) {
    if (!max_objects || max_objects > UINT32_MAX / 4 || max_objects > uint32_t(INT_MAX / 4) ||
        size_t(max_objects) > SIZE_MAX / (sizeof(renderer3d::Vertex3D) * 4) ||
        size_t(max_objects) > SIZE_MAX / sizeof(Binding) || size_t(max_objects) > SIZE_MAX / sizeof(Marker)) {
        fail(error, "invalid viewport capacity");
        return nullptr;
    }
    auto *v = static_cast<Viewport *>(malloc(sizeof(Viewport)));
    if (!v) {
        fail(error, "viewport allocation failed");
        return nullptr;
    }
    *v = {};
    v->max = max_objects;
    v->bindings = static_cast<Binding *>(calloc(max_objects, sizeof(Binding)));
    v->next = static_cast<Binding *>(calloc(max_objects, sizeof(Binding)));
    v->markers = static_cast<Marker *>(malloc(size_t(max_objects) * sizeof(Marker)));
    v->bounds = static_cast<PickBounds *>(calloc(max_objects, sizeof(PickBounds)));
    v->marker_vertices =
        static_cast<renderer3d::Vertex3D *>(malloc(size_t(max_objects) * 4 * sizeof(renderer3d::Vertex3D)));
    // Keep room for canceled requests to drain while new document bindings load.
    v->assets = assets::asset_server_create({asset_root, max_objects * 2, 2, max_objects * 2, 1,
                                             sizeof(Object::mesh), source_budget, payload_budget, 4096});
    if (!v->bindings || !v->next || !v->markers || !v->marker_vertices || !v->bounds || !v->assets ||
        assets::asset_register(v->assets, editor_mesh_loader(&v->mesh_settings), &v->mesh_type) !=
            assets::ASSET_OK ||
        assets::asset_register(v->assets, graphics::texture_asset_loader(&v->texture_settings),
                               &v->texture_type) != assets::ASSET_OK) {
        fail(error, "viewport resources or asset root initialization failed");
        viewport_destroy(v);
        return nullptr;
    }
    v->render = renderer3d::render_create(max_objects, v->assets, v->mesh_type, v->texture_type);
    const char *vs = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 color;
uniform mat4 view_projection;
out vec3 tint;
void main(){gl_Position=view_projection*vec4(position,1);tint=color;})";
    const char *fs = R"(#version 330 core
in vec3 tint;out vec4 fragment;
void main(){fragment=vec4(tint,1);})";
    if (!v->render) {
        fail(error, "viewport render scratch allocation failed");
        viewport_destroy(v);
        return nullptr;
    }
    if (!renderer3d::lit_program_create(&v->lit, error) || !renderer3d::mesh_create(&v->grid, error) ||
        !renderer3d::mesh_create(&v->marker_mesh, error) || !renderer3d::mesh_create(&v->outline, error) ||
        !graphics::shader_link_source(vs, fs, &v->line_program, error)) {
        viewport_destroy(v);
        return nullptr;
    }
    v->line_view = glGetUniformLocation(v->line_program, "view_projection");
    if (v->line_view < 0 || !gl_check(error, "viewport line shader")) {
        fail(error, "viewport line shader missing projection uniform");
        viewport_destroy(v);
        return nullptr;
    }
    return v;
}
void viewport_destroy(Viewport *v) {
    if (!v)
        return;
    release_all(v);
    renderer3d::render_destroy(v->render);
    // The AssetServer owns mesh payload GPU handles, destroyed on this owner thread.
    assets::asset_server_destroy(v->assets);
    renderer3d::lit_program_destroy(&v->lit);
    renderer3d::mesh_destroy(&v->grid);
    renderer3d::mesh_destroy(&v->marker_mesh);
    renderer3d::mesh_destroy(&v->outline);
    graphics::shader_destroy(&v->line_program);
    graphics::target_destroy(&v->target);
    free(v->marker_vertices);
    free(v->bounds);
    free(v->markers);
    free(v->next);
    free(v->bindings);
    free(v);
}

bool viewport_set_theme(Viewport *v, const ThemePalette &p) {
    if (!v)
        return false;
    const ViewColors colors{p.viewport, p.grid, p.axis_x, p.axis_y, p.axis_z, p.axis, p.muted, p.accent};
    const ui::UiColor fields[]{colors.background,  colors.grid,         colors.x,       colors.y, colors.z,
                               colors.mesh_marker, colors.empty_marker, colors.selected};
    for (const auto &color : fields) {
        const float channels[]{color.r, color.g, color.b, color.a};
        for (float channel : channels)
            if (!isfinite(channel) || channel < 0 || channel > 1)
                return false;
    }
    v->colors = colors;
    v->theme_set = v->grid_dirty = v->markers_dirty = true;
    return true;
}

static bool set_root_transform(ecs::EcsWorld *world, const scene::SceneComponents &scene_ids,
                               ecs::EcsEntity e, const scene::Transform &t) {
    scene::GlobalTransform global{};
    return scene::transform_matrix(t, &global.matrix) &&
           ecs::ecs_set(world, e, scene_ids.local, &t) == ecs::ECS_OK &&
           ecs::ecs_set(world, e, scene_ids.global, &global) == ecs::ECS_OK;
}
bool viewport_bind(Viewport *v, Document *doc, graphics::RenderError *error) {
    if (!v || !doc || document_count(doc) > v->max)
        return fail(error, "invalid viewport document");
    auto *world = document_world(doc);
    if (!world)
        return fail(error, "document has no ECS world");
    if (v->document == doc && v->world == world)
        return (ecs::ecs_alive(world, v->camera) && ecs::ecs_alive(world, v->light)) ||
               fail(error, "document runtime camera or light was removed");
    // Build the runtime state in the candidate document before relinquishing
    // previous bindings; a failed New operation can retain the old viewport.
    renderer3d::RenderComponents ids{};
    if (renderer3d::render_register(world, document_scene(doc), &ids) != ecs::ECS_OK)
        return fail(error, "document has insufficient runtime renderer component capacity");
    ecs::EcsEntity camera{}, light_entity{};
    const renderer3d::DirectionalLight light{{.75f, .75f, .75f}, {.25f, .25f, .25f}};
    scene::Transform transform{};
    transform.rotation = orbit_rotation(-.55f, .75f);
    if (ecs::ecs_spawn(world, {&ids.camera, 1}, &camera) != ecs::ECS_OK ||
        ecs::ecs_spawn(world, {&ids.light, 1}, &light_entity) != ecs::ECS_OK ||
        ecs::ecs_set(world, light_entity, ids.light, &light) != ecs::ECS_OK ||
        !set_root_transform(world, ids.scene, light_entity, transform)) {
        if (ecs::ecs_alive(world, light_entity))
            ecs::ecs_despawn(world, light_entity);
        if (ecs::ecs_alive(world, camera))
            ecs::ecs_despawn(world, camera);
        return fail(error, "document runtime camera/light initialization failed");
    }
    // Previous Document world may already have been replaced/destroyed. Only
    // release our own leases, never dereference the old ECS pointer.
    release_all(v);
    v->world = world;
    v->document = doc;
    v->ids = ids;
    v->camera = camera;
    v->light = light_entity;
    v->synced = v->pick_valid = false;
    v->marker_count = 0;
    v->camera_dirty = v->markers_dirty = true;
    v->stats = {};
    return true;
}

static bool apply_binding(Viewport *v, Binding &b, graphics::RenderError *error) {
    const auto *g = static_cast<const scene::GlobalTransform *>(
        ecs::ecs_get_const(v->world, b.entity, v->ids.scene.global));
    b.transform_valid = g && scene::matrix_invertible(g->matrix);
    // Singular authored transforms are valid scene data, but cannot supply a
    // normal matrix. Retain the origin and resource lease, not a broken draw.
    if (!b.path[0] || !b.transform_valid) {
        if (ecs::ecs_has(v->world, b.entity, v->ids.mesh) &&
            ecs::ecs_remove(v->world, b.entity, v->ids.mesh) != ecs::ECS_OK)
            return fail(error, "remove editor mesh component failed");
        return true;
    }
    if (!b.asset.generation && (b.request == assets::ASSET_BUSY || b.request == assets::ASSET_LIMIT))
        b.request = assets::asset_request(v->assets, v->mesh_type, b.path, 0, &b.asset);
    // Pending/failed mesh is not a fabricated replacement; the ECS renderer
    // skips unavailable handles and the viewport still displays its origin marker.
    renderer3d::MeshRenderer mesh{};
    mesh.mesh = b.asset;
    const auto status = ecs::ecs_has(v->world, b.entity, v->ids.mesh)
                            ? ecs::ecs_set(v->world, b.entity, v->ids.mesh, &mesh)
                            : ecs::ecs_add(v->world, b.entity, v->ids.mesh, &mesh);
    return status == ecs::ECS_OK || fail(error, "update editor mesh component failed");
}
static bool sync_document(Viewport *v, Document *doc, graphics::RenderError *error) {
    const uint32_t count = document_count(doc);
    if (count > v->max)
        return fail(error, "viewport object capacity exceeded");
    // Validate the full new snapshot before changing any asset references.
    for (uint32_t i = 0; i < count; ++i) {
        Object object{};
        Binding b{};
        if (!document_object_at(doc, i, &object) || !object.id || (i && object.id <= v->next[i - 1].id) ||
            !document_entity(doc, object.id, &b.entity) || !memchr(object.mesh, 0, sizeof(object.mesh)))
            return fail(error, "invalid document object enumeration");
        b.id = object.id;
        memcpy(b.path, object.mesh, sizeof(b.path));
        b.request = assets::ASSET_BUSY;
        v->next[i] = b;
    }
    // Document enumeration is ordered by stable ID. A linear merge preserves
    // leases on unchanged paths and releases removed/changed paths exactly once.
    uint32_t old = 0;
    for (uint32_t i = 0; i < count; ++i) {
        auto &b = v->next[i];
        while (old < v->count && v->bindings[old].id < b.id)
            release_binding(v, v->bindings[old++]);
        if (old < v->count && v->bindings[old].id == b.id) {
            auto &previous = v->bindings[old++];
            if (!strcmp(previous.path, b.path)) {
                b.asset = previous.asset;
                b.request = previous.request;
                previous.asset = {};
            } else
                release_binding(v, previous);
        }
    }
    while (old < v->count)
        release_binding(v, v->bindings[old++]);
    auto *temp = v->bindings;
    v->bindings = v->next;
    v->next = temp;
    v->count = count;
    // Publish only our runtime mesh components; authored Transform/metadata stay
    // under Document control. Structural changes happen once per edit revision.
    for (uint32_t i = 0; i < count; ++i)
        if (!apply_binding(v, v->bindings[i], error))
            return false;
    v->revision = document_revision(doc);
    v->synced = true;
    v->markers_dirty = true;
    return true;
}
static void update_stats(Viewport *v) {
    v->stats.meshes = v->stats.loading = v->stats.failed = 0;
    const bool jobs_pending = assets::asset_stats(v->assets).pending != 0;
    for (uint32_t i = 0; i < v->count; ++i) {
        const auto &b = v->bindings[i];
        if (!b.path[0])
            continue;
        if (!b.transform_valid) {
            ++v->stats.failed;
            continue;
        }
        assets::AssetInfo info{};
        if (b.asset.generation && assets::asset_info(v->assets, b.asset, &info) == assets::ASSET_OK) {
            if (info.state == assets::ASSET_READY)
                ++v->stats.meshes;
            else if (info.pending)
                ++v->stats.loading;
            else
                ++v->stats.failed;
        } else if (jobs_pending && (b.request == assets::ASSET_BUSY || b.request == assets::ASSET_LIMIT))
            ++v->stats.loading;
        else
            ++v->stats.failed;
    }
}
static bool update_camera(Viewport *v, graphics::RenderError *error) {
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
    v->markers_dirty = true;
    return true;
}
static bool view_matrix(Viewport *v, renderer3d::Matrix4 *out) {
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
static bool update_markers(Viewport *v, const renderer3d::Matrix4 &vp, ObjectId selected,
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
                ? static_cast<const EditorMesh *>(assets::asset_get(v->assets, b.asset, v->mesh_type))
                : nullptr;
        Bounds box{};
        if (g && mesh && b.transform_valid && world_bounds(g->matrix, mesh->bounds, &box)) {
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
bool viewport_draw(Viewport *v, Document *doc, int width, int height, ObjectId selected,
                   graphics::RenderError *error) {
    if (!v || !v->theme_set || width <= 0 || height <= 0)
        return fail(error, "invalid viewport dimensions");
    v->pick_valid = false;
    if (!gl_check(error, "viewport GL preflight") || !viewport_bind(v, doc, error))
        return false;
    const uint32_t pumped = assets::asset_pump(v->assets, pump_budget);
    if (!v->synced || v->revision != document_revision(doc)) {
        if (!sync_document(v, doc, error))
            return false;
        update_stats(v);
    } else if (pumped) {
        v->markers_dirty = true; // newly ready geometry changes bounds
        // A bounded queue may have been full during an edit. Retry only after
        // completions free capacity; never restart failed disk/format requests each frame.
        for (uint32_t i = 0; i < v->count; ++i) {
            auto &b = v->bindings[i];
            if (b.path[0] && b.transform_valid && !b.asset.generation &&
                (b.request == assets::ASSET_BUSY || b.request == assets::ASSET_LIMIT) &&
                !apply_binding(v, b, error))
                return false;
        }
        update_stats(v);
    }
    if (v->target.width != width || v->target.height != height) {
        graphics::RenderTarget next{};
        if (!graphics::target_create(&next, width, height, true, true, graphics::TextureFilter::linear,
                                     error))
            return false;
        graphics::target_destroy(&v->target);
        v->target = next;
        v->camera_dirty = v->markers_dirty = true;
    }
    renderer3d::Matrix4 vp{};
    if (!update_camera(v, error) || !view_matrix(v, &vp))
        return fail(error, "viewport projection failed");
    if (v->grid_dirty) {
        if (!grid_upload(&v->grid, v->colors, error))
            return false;
        v->grid_dirty = false;
    }
    if (!update_markers(v, vp, selected, error) || !gl_check(error, "viewport GL preflight"))
        return false;
    GLint old_read{}, old_draw{}, old_viewport[4]{};
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &old_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &old_draw);
    glGetIntegerv(GL_VIEWPORT, old_viewport);
    graphics::target_bind(&v->target);
    glViewport(0, 0, width, height);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    const auto background = v->colors.background;
    glClearColor(background.r, background.g, background.b, background.a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glUseProgram(v->line_program);
    glUniformMatrix4fv(v->line_view, 1, GL_FALSE, vp.values);
    renderer3d::mesh_draw(v->grid, renderer3d::Primitive::lines);
    bool ok =
        gl_check(error, "viewport grid") &&
        renderer3d::render_draw(v->render, v->world, v->ids, v->camera, v->light, v->lit, nullptr, error);
    if (ok) {
        v->stats.meshes = renderer3d::render_stats(v->render).submitted;
        const float identity[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        glDisable(GL_DEPTH_TEST);
        glUseProgram(v->line_program);
        glUniformMatrix4fv(v->line_view, 1, GL_FALSE, vp.values);
        renderer3d::mesh_draw(v->outline, renderer3d::Primitive::lines);
        glUniformMatrix4fv(v->line_view, 1, GL_FALSE, identity);
        renderer3d::mesh_draw(v->marker_mesh, renderer3d::Primitive::lines);
        ok = gl_check(error, "viewport origin markers");
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(old_read));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(old_draw));
    glViewport(old_viewport[0], old_viewport[1], old_viewport[2], old_viewport[3]);
    v->pick_valid = ok;
    return ok;
}
uint32_t viewport_texture(const Viewport *v) { return v ? v->target.color : 0; }
ViewportStats viewport_stats(const Viewport *v) { return v ? v->stats : ViewportStats{}; }
ObjectId viewport_pick(const Viewport *v, float x, float y) {
    if (!v || !v->pick_valid || !isfinite(x) || !isfinite(y) || x < 0 || y < 0 || x >= v->target.width ||
        y >= v->target.height)
        return 0;
    ObjectId result = 0;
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
        if (ray_box(ray, v->bounds[i].box, view.near_plane / forward_dot, closest, &t) &&
            (t < closest || !result)) {
            closest = t;
            result = v->bounds[i].id;
        }
    }
    return result;
}
void viewport_orbit(Viewport *v, float dx, float dy) {
    if (!v || !isfinite(dx) || !isfinite(dy) || (!dx && !dy))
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
    if (!v || v->target.height <= 0 || !isfinite(dx) || !isfinite(dy) || (!dx && !dy))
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
    if (!v || !isfinite(wheel) || !wheel)
        return;
    const double exponent = fmax(-20, fmin(20, -double(wheel) * zoom_sensitivity));
    const float radius = float(fmax(min_radius, fmin(max_radius, v->radius * exp(exponent))));
    if (radius != v->radius) {
        v->radius = radius;
        v->camera_dirty = true;
    }
}
bool viewport_focus(Viewport *v, Document *doc, ObjectId id) {
    if (!v || v->document != doc || !doc || v->world != document_world(doc) || !id)
        return false;
    ecs::EcsEntity e{};
    if (!document_entity(doc, id, &e))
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
