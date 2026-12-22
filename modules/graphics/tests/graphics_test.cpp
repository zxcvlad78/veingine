#include "veingine/assets/server.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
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
    RenderError error{};
    TextureAssetSettings settings{TextureFormat::rgba8, TextureFilter::nearest};
    const auto loader = texture_asset_loader(&settings);
    CHECK(loader.type_tag == texture_asset_type_tag() && loader.type_tag);
    auto *assets = veingine::assets::asset_server_create({nullptr, 2, 2, 2, 1, 128, 4096, 4096, 256});
    CHECK(assets);
    veingine::assets::AssetTypeId texture_type{}, untagged{};
    auto untagged_loader = loader;
    untagged_loader.type_tag = nullptr;
    CHECK(veingine::assets::asset_register(assets, loader, &texture_type) == veingine::assets::ASSET_OK &&
          veingine::assets::asset_register(assets, untagged_loader, &untagged) == veingine::assets::ASSET_OK);
    CHECK(veingine::assets::asset_type_matches(assets, texture_type, texture_asset_type_tag()) &&
          !veingine::assets::asset_type_matches(assets, untagged, texture_asset_type_tag()));
    veingine::assets::asset_server_destroy(assets);
    Window window{};
    WindowError window_error{};
    if (!window_open(&window, {"test", 64, 64, 3, 3, 0, true, false}, &window_error)) {
        fprintf(stderr, "%s\n", window_error.message);
        return 1;
    }
    RenderTarget target{};
    CHECK(!target_create(&target, 0, 64, true, true, TextureFilter::nearest, &error));
    CHECK(target_create(&target, 64, 64, true, true, TextureFilter::nearest, &error));
    target_bind(&target);
    RenderTarget other{}, third{};
    CHECK(target_create(&other, 16, 16, true, false, TextureFilter::nearest, &error));
    GLint draw = 0, read = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    CHECK(draw == static_cast<GLint>(target.framebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, other.framebuffer);
    glBindTexture(GL_TEXTURE_2D, other.color);
    CHECK(target_create(&third, 16, 16, false, true, TextureFilter::nearest, &error));
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    CHECK(draw == static_cast<GLint>(target.framebuffer) && read == static_cast<GLint>(other.framebuffer));
    RenderTarget rejected{};
    glEnable(static_cast<GLenum>(-1));
    CHECK(!target_create(&rejected, 16, 16, true, false, TextureFilter::nearest, &error));
    CHECK(strstr(error.message, "pending OpenGL error") && !rejected.framebuffer);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
    CHECK(draw == static_cast<GLint>(target.framebuffer) && read == static_cast<GLint>(other.framebuffer));
    GLint texture_binding = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_binding);
    CHECK(texture_binding == static_cast<GLint>(other.color));
    CHECK(glGetError() == GL_NO_ERROR);
    target_bind(&target);
    glClearColor(.25f, .5f, .75f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    unsigned char pixel[4]{};
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &error));
    CHECK(pixel[0] >= 63 && pixel[0] <= 64 && pixel[1] >= 127 && pixel[1] <= 128 && pixel[2] >= 191 &&
          pixel[2] <= 192 && pixel[3] == 255);
    CHECK(!read_rgba({0, 0, 2, 2}, pixel, 4, &error));
    CHECK(!read_rgba({INT32_MAX, 0, 1, 1}, pixel, sizeof(pixel), &error));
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
    glEnable(static_cast<GLenum>(-1));
    CHECK(!texture_create(&t, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, pixel, &error));
    CHECK(strstr(error.message, "pending OpenGL error") && !t.id && glGetError() == GL_NO_ERROR);
    CHECK(texture_create(&t, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, pixel, &error));
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &state);
    CHECK(state == static_cast<GLint>(pbo));
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &state);
    CHECK(state == 32);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &state);
    CHECK(state == static_cast<GLint>(other.color));
    glBindTexture(GL_TEXTURE_2D, t.id);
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
    char vertex_file[] = "/tmp/veingine-vertex-XXXXXX", fragment_file[] = "/tmp/veingine-fragment-XXXXXX";
    int vfd = mkstemp(vertex_file), ffd = mkstemp(fragment_file);
    CHECK(vfd >= 0 && ffd >= 0);
    constexpr char vertex_source[] = "#version 330 core\nvoid main(){gl_Position=vec4(0.0);}\n";
    constexpr char fragment_source[] = "#version 330 core\nout vec4 color;void main(){color=vec4(1.0);}";
    constexpr char suffix[] = "malformed";
    CHECK(write(vfd, vertex_source, sizeof(vertex_source)) == static_cast<ssize_t>(sizeof(vertex_source)));
    CHECK(write(vfd, suffix, sizeof(suffix) - 1) == static_cast<ssize_t>(sizeof(suffix) - 1));
    CHECK(write(ffd, fragment_source, sizeof(fragment_source) - 1) ==
          static_cast<ssize_t>(sizeof(fragment_source) - 1));
    close(vfd);
    close(ffd);
    const bool malformed_rejected = !shader_link_files(vertex_file, fragment_file, &program, &error) &&
                                    !program && strstr(error.message, "embedded NUL");
    CHECK(truncate(vertex_file, sizeof(vertex_source) - 1) == 0);
    const bool valid_linked = shader_link_files(vertex_file, fragment_file, &program, &error);
    unlink(vertex_file);
    unlink(fragment_file);
    CHECK(malformed_rejected && valid_linked && program);
    shader_destroy(&program);
    char fifo_dir[] = "/tmp/veingine-shader-fifo-XXXXXX";
    CHECK(mkdtemp(fifo_dir));
    char fifo[sizeof(fifo_dir) + sizeof("/shader")];
    snprintf(fifo, sizeof(fifo), "%s/shader", fifo_dir);
    CHECK(mkfifo(fifo, 0600) == 0);
    const bool fifo_rejected = !shader_link_files(fifo, fifo, &program, &error) && !program &&
                               strstr(error.message, "invalid shader file or size");
    unlink(fifo);
    rmdir(fifo_dir);
    CHECK(fifo_rejected);
    target_destroy(&other);
    target_destroy(&third);
    target_destroy(&target);
    CHECK(!target.framebuffer && !target.color && !target.depth);
    window_close(&window);
    puts("GPU textures, target, clear/readback and shaders passed");
}
