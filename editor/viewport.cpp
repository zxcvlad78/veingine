#include "viewport.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/level/preview.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/visibility.hpp"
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
// Screen-space interaction settings (pixels and minimum scale multiplier).
constexpr float gizmo_radius = 72.f, gizmo_hit_radius = 8.f, gizmo_center_fraction = .22f;
constexpr float gizmo_min_scale = .01f;
constexpr unsigned gizmo_ring_segments = 48;
constexpr unsigned gizmo_max_segments = 3 * gizmo_ring_segments;
struct GizmoSegment {
    float ax, ay, bx, by, from, to;
    unsigned axis;
};
struct GizmoDrag {
    veingine::level::Object original{}, preview{};
    scene::Matrix4 parent{};
    uint64_t revision{};
    float start_x{}, start_y{}, dx{}, dy{}, factor{};
    unsigned axis{};
    bool active{}, changed{};
};
constexpr size_t source_budget = 16 * 1024 * 1024, payload_budget = 128 * 1024 * 1024;
struct Binding {
    veingine::level::ObjectId id;
    ecs::EcsEntity entity;
    char path[sizeof(veingine::level::Object::mesh)];
    assets::AssetHandle asset;
    assets::AssetStatus request;
    bool transform_valid;
};
// Picking uses the exact same native bounds and ray intersection as the game.
struct PickBounds {
    veingine::level::ObjectId id;
    renderer3d::Bounds3D box;
};
scene::Vec3 corner(const renderer3d::Bounds3D &b, unsigned i) {
    return {i & 1 ? b.max[0] : b.min[0], i & 2 ? b.max[1] : b.min[1], i & 4 ? b.max[2] : b.min[2]};
}
struct ViewColors {
    ui::UiColor background, grid, x, y, z, mesh_marker, empty_marker, selected;
};
scene::Vec3 rgb(ui::UiColor c) { return {c.r, c.g, c.b}; }
struct Marker {
    veingine::level::ObjectId id;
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
    veingine::level::Document *document{};
    ViewportRuntime *runtime{};
    uint64_t world_generation{};
    renderer3d::RenderComponents ids{};
    ecs::EcsEntity camera{}, light{};
    graphics::RenderTarget target{};
    renderer3d::LitProgram lit{};
    renderer3d::Mesh3D grid{}, marker_mesh{}, outline{}, gizmo_mesh{}, preview_mesh{};
    GizmoMode gizmo_mode{GizmoMode::translate};
    GizmoSegment gizmo_segments[gizmo_max_segments]{};
    unsigned gizmo_count{};
    GizmoDrag drag{};
    veingine::level::Preview *preview{};
    bool gizmo_dirty{true};
    uint32_t line_program{};
    GLint line_view{-1};
    uint64_t revision{};
    veingine::level::ObjectId last_selected{};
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
    v->preview = veingine::level::preview_create(max_objects);
    v->marker_vertices =
        static_cast<renderer3d::Vertex3D *>(malloc(size_t(max_objects) * 4 * sizeof(renderer3d::Vertex3D)));
    // Keep room for canceled requests to drain while new document bindings load.
    v->assets = assets::asset_server_create({asset_root, max_objects * 2, 2, max_objects * 2, 1,
                                             sizeof(veingine::level::Object::mesh), source_budget,
                                             payload_budget, 4096});
    if (!v->bindings || !v->next || !v->markers || !v->marker_vertices || !v->bounds || !v->preview ||
        !v->assets ||
        assets::asset_register(v->assets, renderer3d::mesh_file_asset_loader(&v->mesh_settings), &v->mesh_type) !=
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
        !renderer3d::mesh_create(&v->gizmo_mesh, error) ||
        !renderer3d::mesh_create(&v->preview_mesh, error) ||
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
bool viewport_destroy(Viewport *v) {
    if (!v)
        return true;
    if (!viewport_unbind(v)) return false; // caller must not hold an ECS structure lock
    renderer3d::render_destroy(v->render);
    // The AssetServer owns mesh payload GPU handles, destroyed on this owner thread.
    assets::asset_server_destroy(v->assets);
    renderer3d::lit_program_destroy(&v->lit);
    renderer3d::mesh_destroy(&v->grid);
    renderer3d::mesh_destroy(&v->marker_mesh);
    renderer3d::mesh_destroy(&v->outline);
    renderer3d::mesh_destroy(&v->gizmo_mesh);
    renderer3d::mesh_destroy(&v->preview_mesh);
    graphics::shader_destroy(&v->line_program);
    graphics::target_destroy(&v->target);
    free(v->marker_vertices);
    veingine::level::preview_destroy(v->preview);
    free(v->bounds);
    free(v->markers);
    free(v->next);
    free(v->bindings);
    free(v);
    return true;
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
    v->theme_set = v->grid_dirty = v->markers_dirty = v->gizmo_dirty = true;
    return true;
}

static bool set_root_transform(ecs::EcsWorld *world, const scene::SceneComponents &scene_ids,
                               ecs::EcsEntity e, const scene::Transform &t) {
    scene::GlobalTransform global{};
    return scene::transform_matrix(t, &global.matrix) &&
           ecs::ecs_set(world, e, scene_ids.local, &t) == ecs::ECS_OK &&
           ecs::ecs_set(world, e, scene_ids.global, &global) == ecs::ECS_OK;
}
bool viewport_unbind(Viewport *v) {
    if (!v) return false;
    // The Document object itself remains live while attached. Its current
    // world-generation token distinguishes even recycled world addresses.
    if (v->document && v->world_generation == veingine::level::document_world_generation(v->document)) {
        auto *world = veingine::level::document_world(v->document);
        // A locked world cannot safely detach. Probe the owner-thread barrier
        // before any removal, then release it for the structural operations.
        if (!ecs::ecs_lock_structure(world)) return false;
        ecs::ecs_unlock_structure(world);
        v->synced = v->pick_valid = false;
        for (uint32_t i = 0; i < v->count; ++i) {
            const auto e = v->bindings[i].entity;
            if (ecs::ecs_alive(world,e) && ecs::ecs_has(world,e,v->ids.mesh) &&
                ecs::ecs_remove(world,e,v->ids.mesh) != ecs::ECS_OK) return false;
        }
        if (ecs::ecs_alive(world,v->camera) && ecs::ecs_despawn(world,v->camera) != ecs::ECS_OK) return false;
        if (ecs::ecs_alive(world,v->light) && ecs::ecs_despawn(world,v->light) != ecs::ECS_OK) return false;
    }
    release_all(v);
    if (v->runtime && v->runtime->attached == v) v->runtime->attached = nullptr;
    v->runtime = nullptr;
    v->document = nullptr;
    v->world = nullptr;
    v->world_generation = 0;
    v->ids = {};
    v->camera = v->light = {};
    v->synced = v->pick_valid = false;
    v->drag = {};
    v->marker_count = v->bounds_count = 0;
    v->stats = {};
    return true;
}
bool viewport_bind(Viewport *v, veingine::level::Document *doc, ViewportRuntime *runtime, graphics::RenderError *error) {
    if (!v || !doc || !runtime || veingine::level::document_count(doc) > v->max)
        return fail(error, "invalid viewport document");
    auto *world = veingine::level::document_world(doc);
    const auto generation = veingine::level::document_world_generation(doc);
    if (!world || !generation)
        return fail(error, "document has no ECS world");
    if (runtime->attached && runtime->attached != v)
        return fail(error, "document already has an attached viewport");
    if (v->document == doc && v->world_generation == generation) {
        if (v->runtime != runtime) return fail(error,"document runtime companion mismatch");
        if (ecs::ecs_alive(world,v->camera) && ecs::ecs_alive(world,v->light)) return true;
        // A runtime entity was removed by the caller: detach remnants, then
        // recreate with the same registered bundle, never register again.
        if (!viewport_unbind(v)) return fail(error,"detach damaged editor runtime failed");
    }
    if (runtime->world_generation != generation) {
        // The previous world was replaced; no pointer from that world is used.
        if (runtime->attached == v && !viewport_unbind(v)) return fail(error,"detach replaced world failed");
        *runtime = {};
        runtime->world_generation = generation;
    }
    const auto capacity = ecs::ecs_config(world);
    const auto stats = ecs::ecs_stats(world);
    if (capacity.max_entities - stats.entities < 2)
        return fail(error, "document has insufficient runtime entity capacity");
    if (!runtime->registered) {
        if (capacity.max_components - stats.components < renderer3d::runtime_component_count ||
            capacity.max_archetypes - stats.archetypes < 2)
            return fail(error,"document has insufficient runtime renderer capacity");
        if (renderer3d::render_register(world, veingine::level::document_scene(doc), &runtime->ids) != ecs::ECS_OK)
            return fail(error, "document runtime renderer registration failed");
        // Even a later OOM/spawn failure retains the reusable registration;
        // retry uses exactly these IDs, not another irreversible bundle.
        runtime->registered = true;
    }
    const auto ids = runtime->ids;
    ecs::EcsEntity camera{}, light_entity{};
    const renderer3d::DirectionalLight light{{.75f, .75f, .75f}, {.25f, .25f, .25f}};
    scene::Transform transform{};
    transform.rotation = orbit_rotation(-.55f, .75f);
    if (ecs::ecs_reserve(world,{&ids.camera,1},1)!=ecs::ECS_OK ||
        ecs::ecs_reserve(world,{&ids.light,1},1)!=ecs::ECS_OK ||
        ecs::ecs_spawn(world, {&ids.camera, 1}, &camera) != ecs::ECS_OK ||
        ecs::ecs_spawn(world, {&ids.light, 1}, &light_entity) != ecs::ECS_OK ||
        ecs::ecs_set(world, light_entity, ids.light, &light) != ecs::ECS_OK ||
        !set_root_transform(world, ids.scene, light_entity, transform) ||
        !viewport_unbind(v)) {
        if (ecs::ecs_alive(world, light_entity)) ecs::ecs_despawn(world, light_entity);
        if (ecs::ecs_alive(world, camera)) ecs::ecs_despawn(world, camera);
        return fail(error, "document runtime camera/light initialization failed");
    }
    v->world = world;
    v->document = doc;
    v->runtime = runtime;
    v->world_generation = generation;
    runtime->attached = v;
    v->ids = ids;
    v->camera = camera;
    v->light = light_entity;
    v->camera_dirty = v->markers_dirty = v->gizmo_dirty = true;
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
static bool sync_document(Viewport *v, veingine::level::Document *doc, graphics::RenderError *error) {
    const uint32_t count = veingine::level::document_count(doc);
    if (count > v->max)
        return fail(error, "viewport object capacity exceeded");
    // Validate the full new snapshot before changing any asset references.
    for (uint32_t i = 0; i < count; ++i) {
        veingine::level::Object object{};
        Binding b{};
        if (!veingine::level::document_object_at(doc, i, &object) || !object.id ||
            (i && object.id <= v->next[i - 1].id) ||
            !veingine::level::document_entity(doc, object.id, &b.entity) ||
            !memchr(object.mesh, 0, sizeof(object.mesh)))
            return fail(error, "invalid document object enumeration");
        b.id = object.id;
        memcpy(b.path, object.mesh, sizeof(b.path));
        b.request = assets::ASSET_BUSY;
        v->next[i] = b;
    }
    // veingine::level::Document enumeration is ordered by stable ID. A linear merge preserves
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
    // under veingine::level::Document control. Structural changes happen once per edit revision.
    for (uint32_t i = 0; i < count; ++i)
        if (!apply_binding(v, v->bindings[i], error))
            return false;
    v->revision = veingine::level::document_revision(doc);
    v->synced = true;
    v->markers_dirty = v->gizmo_dirty = true;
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
    v->markers_dirty = v->gizmo_dirty = true;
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
static bool update_markers(Viewport *v, const renderer3d::Matrix4 &vp, veingine::level::ObjectId selected,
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
static bool update_gizmo(Viewport *v, const veingine::level::Document *doc,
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
struct DrawScene {
    Viewport *viewport;
    veingine::level::Document *doc;
    renderer3d::Matrix4 vp;
    veingine::level::ObjectId selected;
    graphics::RenderError *error;
    bool previewing;
};
static bool draw_scene(void *user) {
    auto &ctx = *static_cast<DrawScene *>(user);
    auto *v = ctx.viewport;
    const auto &vp = ctx.vp;
    const int width = v->target.width, height = v->target.height;
    auto *error = ctx.error;
    if (ctx.previewing)
        v->markers_dirty = true;
    if (!update_markers(v, vp, ctx.selected, error) || !update_gizmo(v, ctx.doc, ctx.selected, vp, error) ||
        !gl_check(error, "viewport GL preflight"))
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
        if (!ctx.previewing)
            renderer3d::mesh_draw(v->preview_mesh, renderer3d::Primitive::lines);
        glUniformMatrix4fv(v->line_view, 1, GL_FALSE, identity);
        renderer3d::mesh_draw(v->marker_mesh, renderer3d::Primitive::lines);
        renderer3d::mesh_draw(v->gizmo_mesh, renderer3d::Primitive::lines);
        ok = gl_check(error, "viewport origin markers");
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(old_read));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(old_draw));
    glViewport(old_viewport[0], old_viewport[1], old_viewport[2], old_viewport[3]);
    return ok;
}
bool viewport_draw(Viewport *v, veingine::level::Document *doc, int width, int height,
                   veingine::level::ObjectId selected, graphics::RenderError *error) {
    if (!v || v->document != doc || !v->theme_set || width <= 0 || height <= 0)
        return fail(error, "invalid viewport dimensions");
    v->pick_valid = false;
    if (v->drag.active &&
        (v->document != doc || v->drag.revision != veingine::level::document_revision(doc) ||
         v->drag.original.id != selected || width != v->target.width || height != v->target.height)) {
        v->drag = {};
        v->gizmo_dirty = true;
    }
    if (selected != v->last_selected)
        v->gizmo_dirty = true;
    if (!gl_check(error, "viewport GL preflight") || !viewport_bind(v, doc, v->runtime, error))
        return false;
    const uint32_t pumped = assets::asset_pump(v->assets, pump_budget);
    if (!v->synced || v->revision != veingine::level::document_revision(doc)) {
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
        v->camera_dirty = v->markers_dirty = v->gizmo_dirty = true;
    }
    renderer3d::Matrix4 vp{};
    if (!update_camera(v, error) || !view_matrix(v, &vp))
        return fail(error, "viewport projection failed");
    if (v->grid_dirty) {
        if (!grid_upload(&v->grid, v->colors, error))
            return false;
        v->grid_dirty = false;
    }
    DrawScene context{v, doc, vp, selected, error, true};
    if (v->drag.active && v->drag.changed) {
        const auto result =
            veingine::level::preview_apply(v->preview, doc, v->drag.preview.transform, draw_scene, &context);
        if (result != veingine::level::PreviewResult::unavailable) {
            // Cached projected markers describe the scoped preview. Restore
            // authored pick overlays on the next frame, even after cancel.
            v->markers_dirty = true;
            if (result == veingine::level::PreviewResult::restoration_failed)
                return fail(error, "preview global restoration failed");
            return result == veingine::level::PreviewResult::completed;
        }
    }
    context.previewing = false;
    const bool ok = draw_scene(&context);
    v->pick_valid = ok && !v->drag.active;
    return ok;
}
uint32_t viewport_texture(const Viewport *v) { return v ? v->target.color : 0; }
ViewportStats viewport_stats(const Viewport *v) { return v ? v->stats : ViewportStats{}; }
bool viewport_asset_kind_supported(const Viewport *v,const char *kind){
    // Only the actual mesh loader is currently exposed to the authored level.
    // Other schema kinds remain valid portable references but have no editor
    // chooser validation adapter yet.
    return v&&kind&&!strcmp(kind,assets::mesh_asset_kind)&&
        assets::asset_type_matches(v->assets,v->mesh_type,renderer3d::mesh_asset_type_tag());
}
assets::AssetStatus viewport_asset_request(Viewport *v,const char *kind,const char *path,assets::AssetHandle *out){
    if(!viewport_asset_kind_supported(v,kind))return assets::ASSET_INVALID;
    return assets::asset_request(v->assets,v->mesh_type,path,0,out);
}
assets::AssetStatus viewport_asset_poll(Viewport *v,assets::AssetHandle handle,assets::AssetState *state){
    if(!v||!state)return assets::ASSET_INVALID;
    assets::AssetInfo info{};
    auto status=assets::asset_info(v->assets,handle,&info);
    if(status!=assets::ASSET_OK)return status;
    if(info.pending){
        // Bounded owner-thread finalize; normal draw also pumps this server.
        assets::asset_pump(v->assets,1);
        status=assets::asset_info(v->assets,handle,&info);
        if(status!=assets::ASSET_OK)return status;
    }
    *state=info.state;
    return info.state==assets::ASSET_FAILED?info.error.status:assets::ASSET_OK;
}
void viewport_asset_release(Viewport *v,assets::AssetHandle handle){
    if(v&&handle.generation)assets::asset_release(v->assets,handle);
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
