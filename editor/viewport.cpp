#include "viewport_internal.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/graphics/shader.hpp"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace veingine::editor {
using namespace viewport_detail;
namespace viewport_detail {
scene::Vec3 corner(const renderer3d::Bounds3D &b, unsigned i) {
    return {i & 1 ? b.max[0] : b.min[0], i & 2 ? b.max[1] : b.min[1], i & 4 ? b.max[2] : b.min[2]};
}
scene::Vec3 rgb(ui::UiColor c) { return {c.r, c.g, c.b}; }
bool fail(graphics::RenderError *error, const char *description) {
    if (error)
        snprintf(error->message, sizeof(error->message), "%s", description);
    return false;
}
renderer3d::Vec3 vector(scene::Vec3 p) { return {p.x, p.y, p.z}; }
static renderer3d::Vertex3D line_vertex(float x, float y, float z, float r, float g, float b) {
    return {{x, y, z}, {r, g, b}, {0, 0, 0}};
}
void line(renderer3d::Vertex3D *vertices, size_t *count, scene::Vec3 a, scene::Vec3 b, scene::Vec3 color) {
    vertices[(*count)++] = line_vertex(a.x, a.y, a.z, color.x, color.y, color.z);
    vertices[(*count)++] = line_vertex(b.x, b.y, b.z, color.x, color.y, color.z);
}
} // namespace viewport_detail
namespace {
constexpr unsigned grid_cells = 10;
constexpr float grid_step = 1.f;
constexpr size_t source_budget = 16 * 1024 * 1024, payload_budget = 128 * 1024 * 1024;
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
    v->reloads = static_cast<assets::AssetHandle *>(calloc(max_objects, sizeof(assets::AssetHandle)));
    v->markers = static_cast<Marker *>(malloc(size_t(max_objects) * sizeof(Marker)));
    v->bounds = static_cast<PickBounds *>(calloc(max_objects, sizeof(PickBounds)));
    v->preview = veingine::level::preview_create(max_objects);
    v->marker_vertices =
        static_cast<renderer3d::Vertex3D *>(malloc(size_t(max_objects) * 4 * sizeof(renderer3d::Vertex3D)));
    // Keep room for canceled requests to drain while new document bindings load.
    v->assets = assets::asset_server_create({asset_root, max_objects * 2, 2, max_objects * 2, 1,
                                             sizeof(veingine::level::Object::mesh), source_budget,
                                             payload_budget, 4096});
    if (!v->bindings || !v->next || !v->reloads || !v->markers || !v->marker_vertices || !v->bounds || !v->preview ||
        !v->assets ||
        assets::asset_register(v->assets, renderer3d::mesh_file_asset_loader(&v->mesh_settings), &v->mesh_type) !=
            assets::ASSET_OK ||
        assets::asset_register(v->assets, graphics::texture_asset_loader(&v->texture_settings),
                               &v->texture_type) != assets::ASSET_OK) {
        fail(error, "viewport resources or asset root initialization failed");
        viewport_destroy(v);
        return nullptr;
    }
    const assets::AssetKindBinding mesh_binding{assets::mesh_asset_kind,v->mesh_type,
        renderer3d::mesh_asset_type_tag(),&v->mesh_settings};
    if(assets::asset_kind_catalog_create(v->assets,&mesh_binding,1,sizeof(assets::mesh_asset_kind),
                                         &v->asset_kinds)!=assets::ASSET_OK){
        fail(error,"viewport asset kind registration failed");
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
    assets::asset_kind_catalog_destroy(v->asset_kinds);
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
    free(v->reloads);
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
    if (!refresh_scene(v,doc,error))
        return false;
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

} // namespace veingine::editor
