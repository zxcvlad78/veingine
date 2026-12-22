#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui/box.hpp"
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
    auto *c = ui_create({4096, 8, 4, white.id, UiStyle{}});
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
    // Emulate preceding depth-only/stencil/wireframe pipeline state.
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_NEVER, 0, ~0u);
    glEnable(GL_RASTERIZER_DISCARD);
    glEnable(GL_COLOR_LOGIC_OP);
    glLogicOp(GL_CLEAR);
    GLuint sampler{};
    glGenSamplers(1, &sampler);
    glBindSampler(0, sampler);
    check(ui_gl_draw(&r, data, 64, 64, {0, 0, 128, 128}, &e), e.message);
    unsigned char px[4]{};
    check(read_rgba({32, 96, 1, 1}, px, 4, &e) && px[0] >= 126 && px[0] <= 129 && px[2] >= 126 &&
              px[2] <= 129 && px[3] == 255,
          "alpha, culling, HiDPI upper-left");
    GLint bound_sampler{}, polygon[2]{};
    GLboolean write_mask[4]{};
    glGetIntegerv(GL_SAMPLER_BINDING, &bound_sampler);
    glGetIntegerv(GL_POLYGON_MODE, polygon);
    glGetBooleanv(GL_COLOR_WRITEMASK, write_mask);
    // Core profile sets both faces together; the active NVIDIA driver writes
    // only the first entry. The pixel check above verifies filled geometry.
    check(!bound_sampler && polygon[0] == GL_FILL && write_mask[0] &&
              write_mask[1] && write_mask[2] && write_mask[3] && !glIsEnabled(GL_STENCIL_TEST) &&
              !glIsEnabled(GL_RASTERIZER_DISCARD) && !glIsEnabled(GL_COLOR_LOGIC_OP),
          "UI establishes its raster and sampling state");
    glDeleteSamplers(1, &sampler);
    check(read_rgba({32, 32, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "bottom outside clip");
    check(read_rgba({96, 96, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "right outside clip");
    check(r.capacity >= data.vertex_count * sizeof(UiVertex), "frame VBO capacity");
    check(data.command_count == 1, "single clip fixture");
    UiCommand zero_width = data.commands[0];
    zero_width.clip = {.25f, 0, 0, 32};
    UiDrawData empty = data;
    empty.commands = &zero_width;
    glClear(GL_COLOR_BUFFER_BIT);
    check(ui_gl_draw(&r, empty, 64, 64, {0, 0, 128, 128}, &e), e.message);
    check(read_rgba({0, 96, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "fractional zero-width clip");
    zero_width.clip = {0, .25f, 32, 0};
    check(ui_gl_draw(&r, empty, 64, 64, {0, 0, 128, 128}, &e), e.message);
    check(read_rgba({32, 127, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "fractional zero-height clip");
    glEnable(static_cast<GLenum>(-1));
    check(!ui_gl_draw(&r, data, 64, 64, {0, 0, 128, 128}, &e) && glGetError() == GL_NO_ERROR,
          "pending GL error not attributed to UI draw");
    UiCommand invalid{white.id, {0, 0, 64, 64}, 1, 6};
    auto bad = data;
    bad.commands = &invalid;
    check(!ui_gl_draw(&r, bad, 64, 64, {0, 0, 128, 128}, &e), "reject invalid command span");
    check(ui_begin(c, {0, 0, 64, 64}, input) == UI_OK &&
              ui_box(c, {0, 0, 64, 64}, {1, 0, 0, 1}, {1, 1, 1, 1}, {2, 2, 2, 2}, {16, 16, 16, 16}) &&
              ui_end(c) == UI_OK && ui_draw_data(c, &data) == UI_OK,
          "rounded box");
    glClear(GL_COLOR_BUFFER_BIT);
    check(ui_gl_draw(&r, data, 64, 64, {0, 0, 128, 128}, &e), e.message);
    check(read_rgba({1, 126, 1, 1}, px, 4, &e) && px[0] == 0 && px[2] == 255, "rounded corner");
    check(read_rgba({64, 64, 1, 1}, px, 4, &e) && px[0] == 255 && px[2] == 0, "box center");
    check(read_rgba({64, 126, 1, 1}, px, 4, &e) && px[0] == 255 && px[1] == 255 && px[2] == 255,
          "box border");
    ui_destroy(c);
    ui_gl_destroy(&r);
    texture_destroy(&white);
    target_destroy(&target);
    window_close(&w);
    puts("UI GL pixels, clipping, alpha and state passed");
}
