#include "veingine/graphics.hpp"
#include "veingine/platform.hpp"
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
    using namespace veingine;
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
