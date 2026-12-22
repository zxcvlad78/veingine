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
static void wait_mesh(ed::Viewport *v, ed::Document *doc, int w, int h, ed::ObjectId selected) {
    for (unsigned attempt = 0; attempt < 2000; ++attempt) {
        check(ed::viewport_draw(v, doc, w, h, selected, &error), "draw while loading");
        if (ed::viewport_stats(v).meshes == 1)
            return;
        check(!ed::viewport_stats(v).failed, "mesh load failed");
        SDL_Delay(1);
    }
    check(false, "asset load timeout");
}
static size_t non_background(ed::Viewport *v, int w, int h, veingine::ui::UiColor background) {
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
    constexpr int width = 320, height = 240;
    auto *doc = ed::document_create(4, 8, 2, 3, 4);
    auto *v = ed::viewport_create(argv[1], 4, &error);
    check(doc && v && ed::viewport_set_theme(v, dark.palette) && ed::viewport_bind(v, doc, &error),
          "viewport initialization");
    check(ed::viewport_draw(v, doc, width, height, 0, &error) && ed::viewport_stats(v).meshes == 0 &&
              ed::viewport_stats(v).markers == 0 && !ed::viewport_pick(v, width / 2, height / 2),
          "empty document renders grid");
    ed::Object empty{}, mesh{};
    strcpy(empty.name, "Origin marker");
    strcpy(mesh.name, "Mesh object");
    strcpy(mesh.mesh, "cube.mesh");
    mesh.transform.translation.x = 2;
    ed::ObjectId empty_id{}, mesh_id{};
    check(ed::document_add(doc, empty, &empty_id) && ed::document_add(doc, mesh, &mesh_id), "add objects");
    const uint64_t revision = ed::document_revision(doc);
    wait_mesh(v, doc, width, height, empty_id);
    check(ed::viewport_stats(v).markers == 2 && ed::document_count(doc) == 2 &&
              ed::document_revision(doc) == revision &&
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
              ed::document_revision(doc) == revision,
          "theme, resize and navigation preserve authored revision");
    check(ed::viewport_pick(v, resized_w / 2 + 15, resized_h / 2) == mesh_id,
          "pick actual mesh bounds outside origin marker radius");
    const size_t with_mesh = non_background(v, resized_w, resized_h, light.palette.viewport);
    // A candidate with no runtime component/entity reserves cannot bind.
    // The existing viewport must remain usable after the failed candidate is destroyed.
    auto *invalid_candidate = ed::document_create(4, 8);
    check(invalid_candidate && !ed::viewport_bind(v, invalid_candidate, &error),
          "candidate bind fails without runtime reserves");
    ed::document_destroy(invalid_candidate);
    check(ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 1 && ed::document_revision(doc) == revision &&
              ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "failed candidate bind retained previous live scene and mesh");
    check(ed::document_get(doc, mesh_id, &mesh), "read mesh object");
    mesh.transform.scale.x = 0;
    check(ed::document_edit(doc, mesh) && ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 0 && ed::viewport_stats(v).failed == 1 &&
              ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "singular transform marker only, editor survives");
    check(ed::document_undo(doc) && ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 1,
          "undo restores invertible draw");
    check(ed::document_get(doc, mesh_id, &mesh), "read mesh object");
    mesh.mesh[0] = 0;
    check(ed::document_edit(doc, mesh) && ed::viewport_draw(v, doc, resized_w, resized_h, mesh_id, &error) &&
              ed::viewport_stats(v).meshes == 0 && ed::viewport_stats(v).markers == 2 &&
              ed::document_count(doc) == 2,
          "clear mesh path retains origin, removes geometry");
    check(ed::viewport_pick(v, resized_w / 2 + 15, resized_h / 2) != mesh_id,
          "removed mesh no longer contributes selection bounds");
    const size_t without_mesh = non_background(v, resized_w, resized_h, light.palette.viewport);
    check(with_mesh > without_mesh + 100, "actual mesh adds rasterized pixels, not just a marker");
    check(ed::document_undo(doc), "undo mesh path removal");
    wait_mesh(v, doc, resized_w, resized_h, mesh_id);
    check(ed::document_count(doc) == 2 && ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "undo restored mesh and origin selection");
    char path[] = "/tmp/veingine-viewport-XXXXXX";
    int fd = mkstemp(path);
    check(fd >= 0, "temporary scene path");
    close(fd);
    check(ed::document_save(doc, path) && ed::document_load(doc, path), "save/load live scene");
    unlink(path);
    const uint64_t loaded_revision = ed::document_revision(doc);
    check(ed::viewport_bind(v, doc, &error), "rebind replaced world");
    wait_mesh(v, doc, resized_w, resized_h, mesh_id);
    check(ed::document_count(doc) == 2 && ed::document_revision(doc) == loaded_revision &&
              ed::viewport_pick(v, resized_w / 2, resized_h / 2) == mesh_id,
          "new ECS world and asset leases survive rebind without authored mutations");
    ed::viewport_destroy(v);
    ed::document_destroy(doc);
    p::window_close(&window);
    printf("Viewport: real mesh pixels %zu vs marker-only %zu; pick/focus/pan/orbit/zoom, theme, resize, "
           "undo and rebind passed\n",
           with_mesh, without_mesh);
}
