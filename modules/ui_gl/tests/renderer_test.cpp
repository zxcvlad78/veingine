#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::ui;
using namespace veingine::ui_gl;
using namespace veingine::graphics;
using namespace veingine::platform;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "UI GL: %s\n", label);
        exit(1);
    }
}
int main() {
    Window w{};
    WindowError we{};
    RenderError e{};
    check(window_open(&w, {"UI test", 128, 128, 3, 3, 0, true, false}, &we), we.message);
    RenderTarget target{};
    Texture white{};
    unsigned char rgba[]{255, 255, 255, 255};
    check(target_create(&target, 128, 128, true, false, TextureFilter::nearest, &e), e.message);
    check(texture_create(&white, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, rgba, &e), e.message);
    UiGlRenderer r{};
    check(ui_gl_create(&r, &e), e.message);
    auto *c = ui_create({64, 8, 4, white.id, ui_style_dark()});
    check(c, "create");
    UiInput input{};
    check(ui_begin(c, {0, 0, 64, 64}, input) == UI_OK && ui_push_clip(c, {0, 0, 32, 32}) &&
              ui_fill(c, {0, 0, 64, 64}, {1, 0, 0, .5f}) && ui_pop_clip(c) && ui_end(c) == UI_OK,
          "frame");
    UiDrawData data{};
    check(ui_draw_data(c, &data) == UI_OK, "data");
    target_bind(&target);
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    check(ui_gl_draw(&r, data, 64, 64, {0, 0, 128, 128}, &e), e.message);
    unsigned char px[4]{};
    check(read_rgba({32, 96, 1, 1}, px, 4, &e) && px[0] >= 126 && px[0] <= 129 && px[2] >= 126 &&
              px[2] <= 129 && px[3] == 255,
          "alpha, culling, HiDPI upper-left");
    check(read_rgba({32, 32, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "bottom outside clip");
    check(read_rgba({96, 96, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "right outside clip");
    check(r.capacity >= data.vertex_count * sizeof(UiVertex), "frame VBO capacity");
    UiCommand invalid{white.id, {0, 0, 64, 64}, 1, 6};
    auto bad = data;
    bad.commands = &invalid;
    check(!ui_gl_draw(&r, bad, 64, 64, {0, 0, 128, 128}, &e), "reject invalid command span");
    ui_destroy(c);
    ui_gl_destroy(&r);
    texture_destroy(&white);
    target_destroy(&target);
    window_close(&w);
    puts("UI GL pixels, clipping, alpha and state passed");
}
