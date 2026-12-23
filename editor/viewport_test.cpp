#include "veingine/renderer3d/components.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "viewport.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace ed = veingine::editor;
namespace g = veingine::graphics;
namespace p = veingine::platform;
static g::RenderError error{};
static void check(bool valid, const char *what) {
    if (!valid) {
        fprintf(stderr, "viewport: %s (%s)\n", what, error.message);
        exit(1);
    }
}
static void wait_mesh(ed::Viewport *v, veingine::level::Document *doc, int w, int h, veingine::level::ObjectId selected) {
    for (unsigned attempt = 0; attempt < 2000; ++attempt) {
        check(ed::viewport_draw(v, doc, w, h, selected, &error), "draw while loading");
        if (ed::viewport_stats(v).meshes == 1)
            return;
        check(!ed::viewport_stats(v).failed, "mesh load failed");
        SDL_Delay(1);
    }
    check(false, "asset load timeout");
}
static uint8_t *read_pixels(ed::Viewport *v, int w, int h) {
    const size_t count = size_t(w) * h;
    auto *pixels = static_cast<uint8_t *>(malloc(count * 4));
    check(pixels != nullptr, "readback allocation");
    GLint previous{};
    GLuint target{};
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous);
    glGenFramebuffers(1, &target);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ed::viewport_texture(v),
                           0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    check(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
              g::read_rgba({0, 0, w, h}, pixels, count * 4, &error),
          "actual viewport pixel readback");
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(previous));
    glDeleteFramebuffers(1, &target);
    return pixels;
}
static size_t non_background(ed::Viewport *v, int w, int h, veingine::ui::UiColor background) {
    const size_t count = size_t(w) * h;
    auto *pixels = read_pixels(v, w, h);
    const int rgb[]{int(roundf(background.r * 255)), int(roundf(background.g * 255)),
                    int(roundf(background.b * 255))};
    size_t colored = 0;
    for (size_t i = 0; i < count; ++i)
        if (abs(int(pixels[i * 4]) - rgb[0]) > 1 || abs(int(pixels[i * 4 + 1]) - rgb[1]) > 1 ||
            abs(int(pixels[i * 4 + 2]) - rgb[2]) > 1)
            ++colored;
    free(pixels);
    check(colored > 0 && colored < count / 2, "real overlay plus theme background pixels");
    return colored;
}
struct PixelCenter {
    double x, y;
};
static PixelCenter mesh_pixels(ed::Viewport *v, int w, int h, const ed::ThemePalette &palette) {
    auto *pixels = read_pixels(v, w, h);
    // The sample cube is the only lit object. Ignore exact palette colors for
    // background, grid, marker, and gizmo overlays; those are unlit GL lines.
    const veingine::ui::UiColor overlays[]{palette.viewport, palette.grid, palette.axis_x, palette.axis_y,
                                           palette.axis_z,   palette.axis, palette.muted,  palette.accent};
    int colors[sizeof(overlays) / sizeof(overlays[0])][3]{};
    for (unsigned i = 0; i < sizeof(overlays) / sizeof(overlays[0]); ++i) {
        colors[i][0] = int(roundf(overlays[i].r * 255));
        colors[i][1] = int(roundf(overlays[i].g * 255));
        colors[i][2] = int(roundf(overlays[i].b * 255));
    }
    PixelCenter center{};
    size_t count = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto *p = pixels + (size_t(y) * w + x) * 4;
            bool overlay = false;
            for (const auto &rgb : colors)
                if (abs(int(p[0]) - rgb[0]) <= 1 && abs(int(p[1]) - rgb[1]) <= 1 &&
                    abs(int(p[2]) - rgb[2]) <= 1) {
                    overlay = true;
                    break;
                }
            if (!overlay) {
                center.x += x;
                center.y += y;
                ++count;
            }
        }
    free(pixels);
    check(count > 100 && count < size_t(w) * h / 2, "visible lit mesh pixel population");
    return {center.x / count, center.y / count};
}
static veingine::scene::GlobalTransform global_copy(veingine::level::Document *doc, veingine::level::ObjectId id) {
    veingine::ecs::EcsEntity entity{};
    check(veingine::level::document_entity(doc, id, &entity), "test entity");
    const auto *value = static_cast<const veingine::scene::GlobalTransform *>(
        veingine::ecs::ecs_get_const(veingine::level::document_world(doc), entity, veingine::level::document_scene(doc).global));
    check(value != nullptr, "derived global exists");
    return *value;
}
// Find a visible handle by sampling a ring in screen space, independent
// of the chosen orbit angle; the drag still exercises actual public hit testing.
static bool begin_handle(ed::Viewport *v, veingine::level::Document *doc, veingine::level::ObjectId selected, int w, int h, float *x,
                         float *y) {
    constexpr float pi = 3.14159265358979323846f;
    for (unsigned r = 30; r <= 90; r += 5)
        for (unsigned i = 0; i < 72; ++i) {
            const float angle = 2 * pi * i / 72;
            const float px = w * .5f + float(r) * cosf(angle), py = h * .5f + float(r) * sinf(angle);
            if (ed::viewport_gizmo_begin(v, doc, selected, px, py)) {
                *x = px;
                *y = py;
                return true;
            }
        }
    return false;
}
static void mesh_reload(const ed::ThemePalette &palette){
    // Never edit a project asset: use a confined temporary fixture directory.
    char dir[]="/tmp/veingine-mesh-reload-XXXXXX";check(mkdtemp(dir),"reload fixture root");
    char file[128]{};snprintf(file,sizeof(file),"%s/reload.obj",dir);
    auto write=[&](const char *bytes){FILE *f=fopen(file,"wb");check(f,"reload fixture file");
        check(fputs(bytes,f)>=0&&fclose(f)==0,"reload fixture write");};
    auto *doc=veingine::level::document_create(2,4,2,veingine::renderer3d::runtime_component_count,4);
    ed::ViewportRuntime rt{};auto *v=ed::viewport_create(dir,2,&error);
    check(doc&&v&&ed::viewport_set_theme(v,palette)&&ed::viewport_bind(v,doc,&rt,&error),"reload viewport");
    veingine::level::Object mesh{};strcpy(mesh.name,"Reload");strcpy(mesh.mesh,"reload.obj");
    veingine::level::ObjectId first{},second{};check(veingine::level::document_add(doc,mesh,&first),"reload first");
    mesh.transform.translation.x=2;check(veingine::level::document_add(doc,mesh,&second),"shared reload second");
    const auto revision=veingine::level::document_revision(doc);
    constexpr int w=320,h=240;
    auto wait=[&](uint32_t ready,uint32_t failed,uint32_t reload_failed){
        for(unsigned n=0;n<2000;++n){check(ed::viewport_draw(v,doc,w,h,first,&error),"reload draw");
            const auto st=ed::viewport_stats(v);
            if(st.meshes==ready&&st.failed==failed&&st.reload_failed==reload_failed&&!st.loading&&!st.reloading)return;
            SDL_Delay(1);
        }
        check(false,"reload result timeout");
    };
    wait(0,2,0); // absent resource has a failed shared live lease
    write("v -1 0 -1\nv -1 0 1\nv 1 0 1\nv 1 0 -1\nf 1 2 3\nf 1 3 4\n");
    check(ed::viewport_reload_assets(v),"reload absent resource after repair");wait(2,0,0);
    const auto before=non_background(v,w,h,palette.viewport);
    write("not a mesh\n");check(ed::viewport_reload_assets(v),"reload invalid replacement");wait(2,0,2);
    check(non_background(v,w,h,palette.viewport)==before,"failed reload retains actual old pixels");
    write("v -.2 0 -.2\nv -.2 0 .2\nv .2 0 .2\nv .2 0 -.2\nf 1 2 3\nf 1 3 4\n");
    check(ed::viewport_reload_assets(v),"reload smaller valid mesh");wait(2,0,0);
    check(non_background(v,w,h,palette.viewport)<before&&veingine::level::document_revision(doc)==revision,
          "successful reload updates rasterized geometry without authored edit");
    check(ed::viewport_destroy(v),"destroy reload view");veingine::level::document_destroy(doc);
    unlink(file);rmdir(dir);
}
int main(int argc, char **argv) {
    if (argc != 4) {
        fprintf(stderr, "usage: viewport_test ASSET_ROOT DARK_THEME LIGHT_THEME\n");
        return 2;
    }
    ed::Theme dark{}, light{};
    check(ed::theme_load(argv[2], &dark) && ed::theme_load(argv[3], &light), "load test themes");
    p::Window window{};
    p::WindowError window_error{};
    check(p::window_open(&window, {"Viewport regression", 320, 240, 3, 3, 0, true, false}, &window_error),
          window_error.message);
    mesh_reload(dark.palette);
    constexpr int width = 320, height = 240;
    auto *doc = veingine::level::document_create(4, 8, 2, veingine::renderer3d::runtime_component_count, 4);
    ed::ViewportRuntime doc_runtime{},level_runtime{},invalid_runtime{};
    auto *v = ed::viewport_create(argv[1], 4, &error);
    check(doc && v && ed::viewport_set_theme(v, dark.palette) && ed::viewport_bind(v, doc, &doc_runtime, &error),
          "viewport initialization");
    const auto initial_stats=veingine::ecs::ecs_stats(veingine::level::document_world(doc));
    const auto initial_generation=veingine::level::document_world_generation(doc);
    check(initial_stats.entities==2&&doc_runtime.registered&&doc_runtime.attached==v,"single live runtime registration");
    auto *other=ed::viewport_create(argv[1],4,&error);
    check(other&&!ed::viewport_bind(other,doc,&doc_runtime,&error),"reject second viewport with another AssetServer");
    for(unsigned i=0;i<3;++i){
        check(ed::viewport_unbind(v)&&!doc_runtime.attached,"explicit viewport detach");
        const auto detached=veingine::ecs::ecs_stats(veingine::level::document_world(doc));
        check(detached.entities==0&&detached.components==initial_stats.components,"camera/light removed, registration retained");
        check(ed::viewport_bind(v,doc,&doc_runtime,&error)&&ed::viewport_bind(v,doc,&doc_runtime,&error),"bind same registered world repeatedly");
        const auto rebound=veingine::ecs::ecs_stats(veingine::level::document_world(doc));
        check(rebound.entities==2&&rebound.components==initial_stats.components,"no runtime entity or ID duplication");
    }
    auto *locked_world=veingine::level::document_world(doc);
    check(veingine::ecs::ecs_lock_structure(locked_world),"lock bound world");
    check(!ed::viewport_destroy(v)&&doc_runtime.attached==v&&veingine::ecs::ecs_stats(locked_world).entities==2,
          "locked destroy rejects without releasing attachment");
    veingine::ecs::ecs_unlock_structure(locked_world);
    check(ed::viewport_destroy(v),"destroy unlocked viewport");
    check(!doc_runtime.attached&&veingine::ecs::ecs_stats(veingine::level::document_world(doc)).entities==0,"destroy detaches live world");
    v=other;
    check(ed::viewport_set_theme(v,dark.palette)&&ed::viewport_bind(v,doc,&doc_runtime,&error),"recreated viewport reuses registration");
    check(veingine::level::document_world_generation(doc)==initial_generation&&veingine::ecs::ecs_stats(veingine::level::document_world(doc)).components==initial_stats.components,"world token and component IDs unchanged");
    // Reserve enough components but no entity room. Failure must not publish
    // renderer IDs, even if attempted repeatedly.
    ed::ViewportRuntime blocked_runtime{};
    auto *blocked=veingine::level::document_create(1,0,1,veingine::renderer3d::runtime_component_count,4);
    check(blocked,"entity capacity candidate");
    veingine::level::Object single{};strcpy(single.name,"Full");
    veingine::level::ObjectId single_id{};
    check(veingine::level::document_add(blocked,single,&single_id),"fill candidate authored entity");
    const auto blocked_before=veingine::ecs::ecs_stats(veingine::level::document_world(blocked));
    for(unsigned i=0;i<3;++i)check(!ed::viewport_bind(v,blocked,&blocked_runtime,&error),"insufficient runtime entity preflight");
    const auto blocked_after=veingine::ecs::ecs_stats(veingine::level::document_world(blocked));
    check(blocked_before.components==blocked_after.components&&blocked_before.entities==blocked_after.entities&&doc_runtime.attached==v,"failed candidate preserves IDs and old attachment");
    veingine::level::document_destroy(blocked);
    check(ed::viewport_draw(v, doc, width, height, 0, &error) && ed::viewport_stats(v).meshes == 0 &&
              ed::viewport_stats(v).markers == 0 && !ed::viewport_pick(v, width / 2, height / 2),
          "empty document renders grid");
    veingine::level::Object empty{}, mesh{};
    strcpy(empty.name, "Origin marker");
    strcpy(mesh.name, "Mesh object");
    strcpy(mesh.mesh, "cube.mesh");
    mesh.transform.translation.x = 2;
    veingine::level::ObjectId empty_id{}, mesh_id{};
    check(veingine::level::document_add(doc, empty, &empty_id) && veingine::level::document_add(doc, mesh, &mesh_id), "add objects");
    const uint64_t revision = veingine::level::document_revision(doc);
    wait_mesh(v, doc, width, height, empty_id);
    check(ed::viewport_stats(v).markers == 2 && veingine::level::document_count(doc) == 2 &&
              veingine::level::document_revision(doc) == revision &&
              ed::viewport_pick(v, width / 2, height / 2) == empty_id,
          "origin picking without document mutation");
    check(!ed::viewport_pick(v, -1, 0) && !ed::viewport_pick(v, NAN, 0), "invalid click rejection");
    ed::viewport_focus(v, doc, mesh_id);
    check(ed::viewport_draw(v, doc, width, height, mesh_id, &error) &&
              ed::viewport_pick(v, width / 2, height / 2) == mesh_id,
          "focus/pick mesh origin");
    ed::viewport_orbit(v, 12, 8);
    ed::viewport_zoom(v, 2);
    check(ed::viewport_draw(v, doc, width, height, mesh_id, &error) &&
              ed::viewport_pick(v, width / 2, height / 2) == mesh_id,
          "orbit and zoom keep focused origin centered");
    ed::viewport_pan(v, 80, 10);
    check(ed::viewport_draw(v, doc, width, height, mesh_id, &error) &&
              ed::viewport_pick(v, width / 2, height / 2) != mesh_id,
          "pan changes projected origin");
    ed::viewport_focus(v, doc, mesh_id);
    const uint32_t previous_texture = ed::viewport_texture(v);
    constexpr int resized_w = 400, resized_h = 300;
    check(ed::viewport_set_theme(v, light.palette) &&
              ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) && ed::viewport_texture(v) &&
              ed::viewport_texture(v) != previous_texture &&
              ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id &&
              veingine::level::document_revision(doc) == revision,
          "theme, resize and navigation preserve authored revision");
    check(ed::viewport_pick(v, resized_w / 2 + 15, resized_h / 2) == mesh_id,
          "pick actual mesh bounds outside origin marker radius");
    const size_t with_mesh = non_background(v, resized_w, resized_h, light.palette.viewport);
    // A candidate with no runtime component/entity reserves cannot bind.
    // The existing viewport must remain usable after the failed candidate is destroyed.
    auto *invalid_candidate = veingine::level::document_create(4, 8);
    check(invalid_candidate && !ed::viewport_bind(v, invalid_candidate, &invalid_runtime, &error),
          "candidate bind fails without runtime reserves");
    veingine::level::document_destroy(invalid_candidate);
    check(ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 1 && veingine::level::document_revision(doc) == revision &&
              ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "failed candidate bind retained previous live scene and mesh");
    check(veingine::level::document_get(doc, mesh_id, &mesh), "read mesh object");
    mesh.transform.scale.x = 0;
    check(veingine::level::document_edit(doc, mesh) && ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 0 && ed::viewport_stats(v).failed == 1 &&
              ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "singular transform marker only, editor survives");
    check(veingine::level::document_undo(doc) && ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 1,
          "undo restores invertible draw");
    check(veingine::level::document_get(doc, mesh_id, &mesh), "read mesh object");
    mesh.mesh[0] = 0;
    check(veingine::level::document_edit(doc, mesh) && ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 0 && ed::viewport_stats(v).markers == 2 &&
              veingine::level::document_count(doc) == 2,
          "clear mesh path retains origin, removes geometry");
    check(ed::viewport_pick(v, resized_w / 2 + 15, resized_h / 2) != mesh_id,
          "removed mesh no longer contributes selection bounds");
    const size_t without_mesh = non_background(v, resized_w, resized_h, light.palette.viewport);
    check(with_mesh > without_mesh + 100, "actual mesh adds rasterized pixels, not just a marker");
    check(veingine::level::document_undo(doc), "undo mesh path removal");
    wait_mesh(v, doc, resized_w, resized_h, mesh_id);
    check(veingine::level::document_count(doc) == 2 && ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "undo restored mesh and origin selection");
    char path[] = "/tmp/veingine-viewport-XXXXXX";
    int fd = mkstemp(path);
    check(fd >= 0, "temporary scene path");
    close(fd);
    check(veingine::level::document_save(doc, path) && veingine::level::document_load(doc, path), "save/load live scene");
    unlink(path);
    const uint64_t loaded_revision = veingine::level::document_revision(doc);
    check(veingine::level::document_world_generation(doc)!=initial_generation,"successful load changes world-generation token");
    check(ed::viewport_bind(v, doc, &doc_runtime, &error), "rebind replaced world");
    wait_mesh(v, doc, resized_w, resized_h, mesh_id);
    check(veingine::level::document_count(doc) == 2 && veingine::level::document_revision(doc) == loaded_revision &&
              ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "new ECS world and asset leases survive rebind without authored mutations");
    // Parent is deliberately rotated and nonuniformly scaled. Translate edits
    // a parent-space coordinate; rotate and scale edit the child's local axes.
    check(veingine::level::document_get(doc, empty_id, &empty) && veingine::level::document_get(doc, mesh_id, &mesh),
          "gizmo parent and child");
    empty.transform.rotation = {0, 0, sinf(.3f), cosf(.3f)};
    empty.transform.scale = {2, 1, .5f};
    check(veingine::level::document_edit(doc, empty), "gizmo transformed parent");
    mesh.parent = empty_id;
    check(veingine::level::document_edit(doc, mesh) && ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_focus(v, doc, mesh_id),
          "focus child under transformed parent");
    const ed::GizmoMode modes[]{ed::GizmoMode::translate, ed::GizmoMode::rotate, ed::GizmoMode::scale};
    for (const auto mode : modes) {
        ed::viewport_gizmo_mode(v, mode);
        check(ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error), "draw gizmo mode");
        veingine::level::Object original{}, edited{};
        check(veingine::level::document_get(doc, mesh_id, &original), "original gizmo transform");
        const auto before_drag = veingine::level::document_revision(doc);
        float x{}, y{};
        check(begin_handle(v, doc, mesh_id, resized_w, resized_h, &x, &y) && ed::viewport_gizmo_active(v),
              "hit actual projected gizmo");
        check(ed::viewport_gizmo_move(v, doc, x + 17, y + 31) &&
                  ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
                  veingine::level::document_revision(doc) == before_drag && veingine::level::document_get(doc, mesh_id, &edited) &&
                  memcmp(&original.transform, &edited.transform, sizeof(original.transform)) == 0,
              "gizmo preview does not edit authored object");
        check(ed::viewport_gizmo_end(v, doc, false) && !ed::viewport_gizmo_active(v) &&
                  veingine::level::document_revision(doc) == before_drag,
              "cancel leaves authored revision");
        check(ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
                  begin_handle(v, doc, mesh_id, resized_w, resized_h, &x, &y),
              "gizmo re-hit after cancel");
        check(ed::viewport_gizmo_move(v, doc, x + 17, y + 31) &&
                  ed::viewport_gizmo_move(v, doc, x + 22, y + 37) && ed::viewport_gizmo_end(v, doc, true) &&
                  veingine::level::document_revision(doc) == before_drag + 1 && veingine::level::document_get(doc, mesh_id, &edited) &&
                  memcmp(&original.transform, &edited.transform, sizeof(original.transform)) != 0,
              "gizmo commits one operation");
        check(veingine::level::document_undo(doc) && veingine::level::document_get(doc, mesh_id, &edited) &&
                  memcmp(&original.transform, &edited.transform, sizeof(original.transform)) == 0,
              "one undo restores original transform");
    }
    // Move the unrendered parent: only its descendant's lit mesh can move
    // these pixels. Marker/box/gizmo line colors are explicitly excluded.
    check(veingine::level::document_get(doc, mesh_id, &mesh), "subtree child");
    mesh.transform.translation = {.5f, .2f, 0};
    check(veingine::level::document_edit(doc, mesh) && ed::viewport_draw(v, doc, resized_w, resized_h, empty_id, &error) &&
              ed::viewport_focus(v, doc, empty_id),
          "focus subtree root");
    ed::viewport_gizmo_mode(v, ed::GizmoMode::translate);
    check(ed::viewport_gizmo_current_mode(v) == ed::GizmoMode::translate &&
              ed::viewport_draw(v, doc, resized_w, resized_h, empty_id, &error),
          "subtree gizmo draw");
    const auto parent_global = global_copy(doc, empty_id), child_global = global_copy(doc, mesh_id);
    const auto original_center = mesh_pixels(v, resized_w, resized_h, light.palette);
    const auto original_revision = veingine::level::document_revision(doc);
    veingine::level::Object before_parent{}, before_child{}, after_parent{}, after_child{};
    check(veingine::level::document_get(doc, empty_id, &before_parent) && veingine::level::document_get(doc, mesh_id, &before_child),
          "canonical subtree before");
    float x{}, y{};
    check(begin_handle(v, doc, empty_id, resized_w, resized_h, &x, &y) &&
              ed::viewport_gizmo_move(v, doc, x + 24, y + 31) &&
              ed::viewport_draw(v, doc, resized_w, resized_h, empty_id, &error),
          "draw parent drag subtree");
    const auto moved_center = mesh_pixels(v, resized_w, resized_h, light.palette);
    check(hypot(moved_center.x - original_center.x, moved_center.y - original_center.y) > 5,
          "actual descendant lit geometry moves during preview");
    const auto restored_parent = global_copy(doc, empty_id), restored_child = global_copy(doc, mesh_id);
    check(veingine::level::document_revision(doc) == original_revision && veingine::level::document_get(doc, empty_id, &after_parent) &&
              veingine::level::document_get(doc, mesh_id, &after_child) &&
              memcmp(&before_parent.transform, &after_parent.transform, sizeof(before_parent.transform)) ==
                  0 &&
              memcmp(&before_child.transform, &after_child.transform, sizeof(before_child.transform)) == 0 &&
              memcmp(&parent_global, &restored_parent, sizeof(parent_global)) == 0 &&
              memcmp(&child_global, &restored_child, sizeof(child_global)) == 0,
          "preview leaves all local and derived global transforms byte-identical after draw");
    check(ed::viewport_gizmo_end(v, doc, false) &&
              ed::viewport_draw(v, doc, resized_w, resized_h, empty_id, &error),
          "cancel subtree preview");
    const auto canceled_center = mesh_pixels(v, resized_w, resized_h, light.palette);
    check(hypot(canceled_center.x - original_center.x, canceled_center.y - original_center.y) < .1 &&
              veingine::level::document_revision(doc) == original_revision,
          "cancel restores actual mesh rasterization");
    // A real level can render every combination of independently registered
    // project archetype components, not just the original Transform signature.
    const veingine::schema::Schema kinds[]{
        {"test.a", "A", nullptr, nullptr, {0, 1, veingine::ecs::ECS_ARCHETYPE}, 0, false},
        {"test.b", "B", nullptr, nullptr, {0, 1, veingine::ecs::ECS_ARCHETYPE}, 0, false}};
    const uint32_t authored = veingine::level::document_authored_archetype_capacity(4, kinds, 2);
    auto *level = veingine::level::document_create(4, 16, 2, veingine::renderer3d::runtime_component_count, authored + 4, kinds, 2);
    check(level && authored == 4, "archetype capacity for level and render variants");
    veingine::level::ObjectId entities[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        veingine::level::Object object{};
        snprintf(object.name, sizeof(object.name), "Object %u", i);
        snprintf(object.mesh, sizeof(object.mesh), "%s", i == 3 ? "example.obj" : "cube.mesh");
        object.transform.translation = {float(i % 2) * 1.4f, .5f, float(i / 2) * 1.4f};
        check(veingine::level::document_add(level, object, &entities[i]) &&
                  (!(i & 1) || veingine::level::document_component_add(level, entities[i], 4)) &&
                  (!(i & 2) || veingine::level::document_component_add(level, entities[i], 5)), "level component combination");
    }
    auto wait_level = [&] {
        for (unsigned attempt = 0; attempt < 2000; ++attempt) {
            check(ed::viewport_draw(v, level, resized_w, resized_h, entities[0], &error), "draw level");
            const auto stats = ed::viewport_stats(v);
            check(!stats.failed, "native/OBJ asset load in level");
            if (stats.meshes == 4 && !stats.loading) return;
            SDL_Delay(1);
        }
        check(false, "four visible meshes in all archetypes");
    };
    check(ed::viewport_bind(v, level, &level_runtime, &error) && !doc_runtime.attached &&
          veingine::ecs::ecs_stats(veingine::level::document_world(doc)).entities==veingine::level::document_count(doc) && ed::viewport_focus(v, level, entities[0]), "bind level");
    ed::viewport_zoom(v, -8);
    wait_level();
    check(veingine::level::document_component_add(level, entities[0], 4) &&
              veingine::level::document_component_remove(level, entities[3], 5), "edit live render archetypes");
    wait_level();
    char level_path[] = "/tmp/veingine-level-XXXXXX";
    const int level_fd = mkstemp(level_path);
    check(level_fd >= 0, "level file fixture");
    close(level_fd);
    check(veingine::level::document_save(level, level_path) && veingine::level::document_load(level, level_path) &&
              ed::viewport_bind(v, level, &level_runtime, &error), "load level with native and custom components");
    unlink(level_path);
    wait_level();
    check(veingine::level::document_component_present(level, entities[0], 4) &&
              !veingine::level::document_component_present(level, entities[3], 5), "level component memberships restored");
    check(ed::viewport_destroy(v),"destroy level viewport");
    check(!level_runtime.attached&&veingine::ecs::ecs_stats(veingine::level::document_world(level)).entities==veingine::level::document_count(level),"destroy removes runtime entities from populated document");
    veingine::level::document_destroy(level);
    veingine::level::document_destroy(doc);
    p::window_close(&window);
    printf("Viewport: real mesh pixels %zu vs marker-only %zu; pick/focus/pan/orbit/zoom, theme, resize, "
           "undo and rebind passed\n",
           with_mesh, without_mesh);
}
