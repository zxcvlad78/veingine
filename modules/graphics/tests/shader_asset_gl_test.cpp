#include "veingine/assets/shader_source.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/watch.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/graphics/shader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace {
namespace a = veingine::assets;
namespace g = veingine::graphics;
namespace p = veingine::platform;
g::RenderError error{};
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "shader asset GL:%d: %s (%s)\n", __LINE__, #x, error.message); exit(1); } } while (0)
constexpr char vertex_red[] =
    "#version 330 core\nout vec3 tint;void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
    "gl_Position=vec4(p*2.-1.,0.,1.);tint=vec3(1.,0.,0.);}";
constexpr char vertex_green[] =
    "#version 330 core\nout vec3 tint;void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
    "gl_Position=vec4(p*2.-1.,0.,1.);tint=vec3(0.,1.,0.);}";
constexpr char fragment[] =
    "#version 330 core\nin vec3 tint;out vec4 color;void main(){color=vec4(tint,1.);}";
constexpr char fragment_blue[] =
    "#version 330 core\nout vec4 color;void main(){color=vec4(0.,0.,1.,1.);}";
constexpr char fragment_bad_syntax[] = "#version 330 core\ninvalid shader";
constexpr char fragment_bad_link[] =
    "#version 330 core\nin vec2 tint;out vec4 color;void main(){color=vec4(tint,0.,1.);}";

void write_file(const char *path, const char *bytes, size_t size) {
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(bytes, 1, size, f) == size && fclose(f) == 0);
}
void drain(a::AssetServer *server) {
    const uint64_t deadline = SDL_GetTicks() + 3000;
    while (a::asset_stats(server).pending && SDL_GetTicks() < deadline) {
        if (!a::asset_pump(server, 8)) SDL_Delay(1);
    }
    CHECK(!a::asset_stats(server).pending);
}
void pixel(const g::RenderTarget &target, uint32_t program, uint8_t r, uint8_t green, uint8_t b) {
    g::target_bind(&target);
    glViewport(0, 0, target.width, target.height);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    uint8_t rgba[4]{};
    glReadPixels(2, 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glUseProgram(0);
    CHECK(glGetError() == GL_NO_ERROR && rgba[0] == r && rgba[1] == green && rgba[2] == b && rgba[3] == 255);
}
bool equal(a::AssetHandle a, a::AssetHandle b) {
    return a.owner == b.owner && a.slot == b.slot && a.generation == b.generation;
}
void unchanged(const g::ShaderAssetProgram &out, const g::ShaderAssetProgram &old) {
    CHECK(out.program == old.program && equal(out.vertex, old.vertex) && equal(out.fragment, old.fragment) &&
          out.vertex_revision == old.vertex_revision && out.fragment_revision == old.fragment_revision);
}
void attachment(const g::ShaderAssetProgram &out) {
    GLint attached = -1;
    glGetProgramiv(out.program, GL_ATTACHED_SHADERS, &attached);
    CHECK(attached == 0);
}
}
int main() {
    p::Window window{};
    p::WindowError window_error{};
    if (!p::window_open(&window, {"shader asset fixture", 32, 32, 3, 3, 0, true, false}, &window_error)) {
        fprintf(stderr, "%s\n", window_error.message);
        return 1;
    }
    g::RenderTarget target{};
    CHECK(g::target_create(&target, 16, 16, true, false, g::TextureFilter::nearest, &error));
    GLuint vao{};
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    CHECK(vao);
    char dir[] = "/tmp/veingine-shader-gl-XXXXXX";
    CHECK(mkdtemp(dir));
    char vpath[128], fpath[128], archive[128];
    CHECK(snprintf(vpath, sizeof(vpath), "%s/v.glsl", dir) > 0 &&
          snprintf(fpath, sizeof(fpath), "%s/f.glsl", dir) > 0 &&
          snprintf(archive, sizeof(archive), "%s/stages.vngpck", dir) > 0);
    write_file(vpath, vertex_red, sizeof(vertex_red) - 1);
    write_file(fpath, fragment, sizeof(fragment) - 1);
    const a::PackLimits limits{8, 4096, 128, 4096, 32768};
    const char *keys[]{"v.glsl", "f.glsl"};
    CHECK(a::asset_pack_write(dir, archive, keys, 2, limits).status == a::ASSET_OK);
    a::AssetConfig config{dir, 4, 2, 4, 1, 128, 4096, 32768, 512};
    config.max_watches=2;
    auto *server = a::asset_server_create(config);
    a::AssetTypeId type{}, raw{};
    a::AssetHandle v{}, f{}, wrong{};
    CHECK(server && a::asset_register(server, a::shader_source_loader(), &type) == a::ASSET_OK &&
          a::asset_register(server, a::raw_bytes_asset_loader(), &raw) == a::ASSET_OK);
    CHECK(a::asset_request(server, type, "v.glsl", 0, &v) == a::ASSET_OK &&
          a::asset_request(server, type, "f.glsl", 0, &f) == a::ASSET_OK &&
          a::asset_watch(server,v)==a::ASSET_OK && a::asset_watch(server,f)==a::ASSET_OK);
    g::ShaderAssetProgram out{};
    CHECK(!g::shader_asset_program_update(server, v, f, &out, &error) && !out.program);
    drain(server);
    CHECK(g::shader_asset_program_update(server, v, f, &out, &error) &&
          out.vertex_revision == 1 && out.fragment_revision == 1);
    const auto first = out;
    pixel(target, out.program, 255, 0, 0);
    attachment(out);
    const auto memory = a::asset_stats(server);
    CHECK(a::asset_watch_poll(server,2)==2);drain(server);
    CHECK(g::shader_asset_program_update(server,v,f,&out,&error));unchanged(out,first);
    CHECK(a::asset_watch_stats(server).unchanged==2&&a::asset_stats(server).publications==memory.publications);
    pixel(target,out.program,255,0,0);
    const uint64_t start = SDL_GetPerformanceCounter();
    constexpr uint32_t unchanged_updates = 10000;
    for (uint32_t i = 0; i < unchanged_updates; ++i) {
        CHECK(g::shader_asset_program_update(server, v, f, &out, &error));
        unchanged(out, first);
    }
    const double millis = double(SDL_GetPerformanceCounter() - start) * 1000 / double(SDL_GetPerformanceFrequency());
    CHECK(a::asset_stats(server).payload_bytes == memory.payload_bytes &&
          a::asset_stats(server).metadata_bytes == memory.metadata_bytes &&
          a::asset_stats(server).publications == memory.publications);
    printf("unchanged %u updates %.6fms, payload %zu B, metadata %zu B, program %u unchanged\n",
           unchanged_updates, millis, memory.payload_bytes, memory.metadata_bytes, out.program);

    // Updating one source while the other is pending cannot link a mixed pair.
    write_file(vpath, vertex_green, sizeof(vertex_green) - 1);
    write_file(fpath, fragment, sizeof(fragment)); // contains NUL
    CHECK(a::asset_watch_poll(server,2)==2);
    CHECK(!g::shader_asset_program_update(server, v, f, &out, &error));
    unchanged(out, first);
    drain(server);
    a::AssetInfo info{};
    CHECK(a::asset_info(server, f, &info) == a::ASSET_OK && info.error.status == a::ASSET_DECODE &&
          info.state == a::ASSET_READY && info.revision == 1);
    CHECK(!g::shader_asset_program_update(server, v, f, &out, &error));
    unchanged(out, first);
    pixel(target, out.program, 255, 0, 0);
    write_file(fpath, fragment, sizeof(fragment) - 1);
    CHECK(a::asset_watch_poll(server,2)==2);
    drain(server);
    CHECK(g::shader_asset_program_update(server, v, f, &out, &error) &&
          out.vertex_revision == 2 && out.fragment_revision == 2 && !glIsProgram(first.program));
    const auto second = out;
    pixel(target, out.program, 0, 255, 0);
    attachment(out);

    // Source-byte validation is distinct from the native compiler and linker.
    write_file(fpath, fragment_bad_syntax, sizeof(fragment_bad_syntax) - 1);
    CHECK(a::asset_watch_poll(server,2)==2);
    drain(server);
    CHECK(a::asset_info(server, f, &info) == a::ASSET_OK && info.error.status == a::ASSET_OK &&
          info.revision == 3 && !g::shader_asset_program_update(server, v, f, &out, &error));
    unchanged(out, second);
    pixel(target, out.program, 0, 255, 0);
    write_file(fpath, fragment_bad_link, sizeof(fragment_bad_link) - 1);
    CHECK(a::asset_watch_poll(server,2)==2);
    drain(server);
    CHECK(!g::shader_asset_program_update(server, v, f, &out, &error));
    unchanged(out, second);
    pixel(target, out.program, 0, 255, 0);
    write_file(fpath, fragment_blue, sizeof(fragment_blue) - 1);
    CHECK(a::asset_watch_poll(server,2)==2);
    drain(server);
    CHECK(g::shader_asset_program_update(server, v, f, &out, &error) &&
          out.fragment_revision == 5 && !glIsProgram(second.program));
    const auto third = out;
    pixel(target, out.program, 0, 0, 255);
    attachment(out);

    CHECK(a::asset_request_memory(server, raw, "wrong", 0, fragment, sizeof(fragment) - 1, &wrong) == a::ASSET_OK);
    drain(server);
    CHECK(!g::shader_asset_program_update(server, v, wrong, &out, &error));
    unchanged(out, third);
    CHECK(a::asset_release(server, f) == a::ASSET_OK);
    CHECK(!g::shader_asset_program_update(server, v, f, &out, &error));
    unchanged(out, third);
    pixel(target, out.program, 0, 0, 255);
    CHECK(a::asset_release(server, v) == a::ASSET_OK && a::asset_release(server, wrong) == a::ASSET_OK);
    CHECK(a::asset_server_destroy(server) == a::ASSET_OK);

    // Actual packed source program remains red after source disk deletion;
    // revisions alone cannot alias a different server's same slot/generation.
    CHECK(unlink(vpath) == 0 && unlink(fpath) == 0);
    config.root = nullptr;
    config.max_watches=0;
    auto *pack = a::asset_server_create_packed(config, archive, limits);
    a::AssetTypeId packed_type{};
    a::AssetHandle pv{}, pf{};
    CHECK(pack && a::asset_register(pack, a::shader_source_loader(), &packed_type) == a::ASSET_OK &&
          a::asset_request(pack, packed_type, "v.glsl", 0, &pv) == a::ASSET_OK &&
          a::asset_request(pack, packed_type, "f.glsl", 0, &pf) == a::ASSET_OK);
    drain(pack);
    CHECK(a::asset_watch(pack,pv)==a::ASSET_INVALID&&a::asset_watch_poll(pack,2)==0);
    CHECK(!g::shader_asset_program_update(pack, v, pf, &out, &error));
    unchanged(out, third);
    CHECK(g::shader_asset_program_update(pack, pv, pf, &out, &error) &&
          out.vertex_revision == 1 && out.fragment_revision == 1 && !glIsProgram(third.program));
    pixel(target, out.program, 255, 0, 0);
    attachment(out);
    const auto last = out.program;
    g::shader_asset_program_destroy(&out);
    CHECK(!out.program && !out.vertex.owner && !out.fragment_revision && !glIsProgram(last));
    CHECK(a::asset_server_destroy(pack) == a::ASSET_OK && unlink(archive) == 0 && rmdir(dir) == 0);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    g::target_destroy(&target);
    p::window_close(&window);
    puts("Actual OpenGL watched shader source disk/package revisions: red -> green -> blue -> red; invalid candidate preserved old executable");
}
