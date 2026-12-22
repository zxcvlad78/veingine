#include "veingine/graphics/device.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #x, error.message);                      \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main() {
    using namespace veingine::graphics;
    using namespace veingine::platform;
    Window window{};
    WindowError window_error{};
    RenderError error{};
    if (!window_open(&window, {"test", 64, 64, 3, 3, 0, true, false}, &window_error)) {
        fprintf(stderr, "%s\n", window_error.message);
        return 1;
    }
    RenderTarget target{};
    CHECK(!target_create(&target, 0, 64, true, true, TextureFilter::nearest, &error));
    CHECK(target_create(&target, 64, 64, true, true, TextureFilter::nearest, &error));
    target_bind(&target);
    glClearColor(.25f, .5f, .75f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    unsigned char pixel[4]{};
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &error));
    CHECK(pixel[0] >= 63 && pixel[0] <= 64 && pixel[1] >= 127 && pixel[1] <= 128 && pixel[2] >= 191 &&
          pixel[2] <= 192 && pixel[3] == 255);
    CHECK(!read_rgba({0, 0, 2, 2}, pixel, 4, &error));
    GLuint pbo = 0;
    glGenBuffers(1, &pbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
    glBufferData(GL_PIXEL_PACK_BUFFER, 4096, nullptr, GL_STREAM_READ);
    glPixelStorei(GL_PACK_ROW_LENGTH, 32);
    glPixelStorei(GL_PACK_SKIP_ROWS, 2);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 3);
    const unsigned char marker = 0xcd;
    unsigned char guarded[12];
    for (auto &b : guarded)
        b = marker;
    CHECK(read_rgba({32, 32, 1, 1}, guarded + 4, 4, &error));
    CHECK(guarded[0] == marker && guarded[3] == marker && guarded[8] == marker && guarded[11] == marker);
    CHECK(guarded[4] == pixel[0] && guarded[5] == pixel[1] && guarded[6] == pixel[2]);
    GLint state = 0;
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &state);
    CHECK(state == static_cast<GLint>(pbo));
    glGetIntegerv(GL_PACK_ROW_LENGTH, &state);
    CHECK(state == 32);
    glGetIntegerv(GL_PACK_SKIP_ROWS, &state);
    CHECK(state == 2);
    glGetIntegerv(GL_PACK_SKIP_PIXELS, &state);
    CHECK(state == 3);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 32);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 2);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 3);
    Texture t{};
    CHECK(texture_create(&t, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, pixel, &error));
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &state);
    CHECK(state == static_cast<GLint>(pbo));
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &state);
    CHECK(state == 32);
    unsigned char downloaded[4]{};
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, downloaded);
    CHECK(downloaded[0] == pixel[0] && downloaded[1] == pixel[1] && downloaded[2] == pixel[2] &&
          downloaded[3] == pixel[3]);
    texture_destroy(&t);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glDeleteBuffers(1, &pbo);
    uint32_t program = 0;
    CHECK(!shader_link_source("malformed", "malformed", &program, &error));
    CHECK(!program);
    CHECK(shader_link_source("#version 330 core\nvoid main(){gl_Position=vec4(0.0);}",
                             "#version 330 core\nout vec4 color;void main(){color=vec4(1.0);}", &program,
                             &error));
    shader_destroy(&program);
    CHECK(!program);
    target_destroy(&target);
    CHECK(!target.framebuffer && !target.color && !target.depth);
    window_close(&window);
    puts("GPU textures, target, clear/readback and shaders passed");
}
