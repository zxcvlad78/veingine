#include "veingine/platform.hpp"
#include "veingine/render.hpp"
#include "veingine/sprite.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
using namespace veingine;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s (%s)\n", __FILE__, __LINE__, #x, err.message);                        \
            exit(1);                                                                                         \
        }                                                                                                    \
    } while (0)
int main() {
    RenderError err{};
    Window w{};
    CHECK(window_open(&w, {"Veingine GPU test", 128, 96, 3, 3, 0, true, false}, &err));
    RenderTarget target{};
    CHECK(target_create(&target, 64, 64, true, true, TextureFilter::nearest, &err));
    target_bind(&target);
    const char *vs3 = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 color;
layout(location=3) in vec3 next_position;
layout(location=5) in mat4 instance_transform;
uniform bool instanced;
uniform float frame_mix;
out vec3 tint;
void main(){vec4 p=vec4(mix(position,next_position,frame_mix),1.0);gl_Position=instanced?instance_transform*p:p;tint=color;})";
    const char *fs3 = R"(#version 330 core
in vec3 tint;out vec4 fragment;void main(){fragment=vec4(tint,1.0);})";
    uint32_t program = 0;
    CHECK(shader_link_source(vs3, fs3, &program, &err));
    uint32_t invalid = 0;
    CHECK(!shader_link_source("malformed", fs3, &invalid, &err));
    const Vertex3D vertices[] = {
        {{-.9f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}}, {{.9f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},
        {{0, .9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},     {{-.9f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}},
        {{-.4f, -.9f, 0}, {.1f, .2f, .9f}, {0, 0, 1}}, {{-.7f, -.4f, 0}, {.1f, .2f, .9f}, {0, 0, 1}}};
    const uint32_t indices[] = {0, 1, 2}, bad[] = {0, 1, 3};
    Mesh3D mesh{};
    CHECK(mesh_create(&mesh, &err));
    CHECK(!mesh_upload(&mesh, vertices, 3, 2, bad, 3, MeshUsage::immutable, &err));
    CHECK(mesh_upload(&mesh, vertices, 3, 2, indices, 3, MeshUsage::immutable, &err));
    CHECK(!mesh_select_frames(&mesh, 2, 0, &err));
    CHECK(mesh_select_frames(&mesh, 0, 1, &err));
    glUseProgram(program);
    glUniform1f(glGetUniformLocation(program, "frame_mix"), 0);
    glEnable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw(mesh, Primitive::triangles);
    unsigned char pixel[4]{};
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200 && pixel[0] < 40);
    glUniform1f(glGetUniformLocation(program, "frame_mix"), 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw(mesh, Primitive::triangles);
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] < 5);
    CHECK(mesh_select_frames(&mesh, 0, 0, &err));
    glUniform1f(glGetUniformLocation(program, "frame_mix"), 0);
    glUniform1i(glGetUniformLocation(program, "instanced"), 1);
    const Instance3D transforms[] = {{{.25f, 0, 0, 0, 0, .25f, 0, 0, 0, 0, 1, 0, -.5f, 0, 0, 1}},
                                     {{.25f, 0, 0, 0, 0, .25f, 0, 0, 0, 0, 1, 0, .5f, 0, 0, 1}}};
    CHECK(mesh_upload_instances(&mesh, transforms, 2, MeshUsage::immutable, &err));
    CHECK(!mesh_upload_instances(&mesh, nullptr, 2, MeshUsage::stream, &err));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw_instances(mesh, Primitive::triangles);
    CHECK(read_rgba({16, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(read_rgba({48, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] < 5);
    // Switch to non-indexed mesh without recreating instance geometry.
    CHECK(mesh_upload(&mesh, vertices, 3, 1, nullptr, 0, MeshUsage::stream, &err));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw_instances(mesh, Primitive::triangles);
    CHECK(read_rgba({16, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(read_rgba({48, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] > 200);
    CHECK(mesh_upload_instances(&mesh, nullptr, 0, MeshUsage::stream, &err));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    mesh_draw_instances(mesh, Primitive::triangles);
    CHECK(read_rgba({16, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[2] < 5);
    // Generic 2D UV layout and alpha blending into the same actual framebuffer.
    const char *vs2 = R"(#version 330 core
layout(location=0) in vec2 point;layout(location=1) in vec2 texcoord;layout(location=2) in vec4 color;
uniform vec2 viewport;out vec2 uv;out vec4 tint;
void main(){gl_Position=vec4(point.x/viewport.x*2-1,1-point.y/viewport.y*2,0,1);uv=texcoord;tint=color;})";
    const char *fs2 = R"(#version 330 core
in vec2 uv;in vec4 tint;uniform sampler2D atlas;out vec4 fragment;
void main(){fragment=texture(atlas,uv)*tint;})";
    uint32_t ui = 0;
    CHECK(shader_link_source(vs2, fs2, &ui, &err));
    Batch2D batch{};
    CHECK(batch2d_create(&batch, ui, &err));
    unsigned char rgba[] = {255, 0, 0, 255};
    Texture texture{};
    CHECK(texture_create(&texture, 1, 1, TextureFormat::rgba8, TextureFilter::nearest, rgba, &err));
    const Vertex2D quad[] = {{{0, 0}, {0, 0}, {1, 1, 1, .5f}},   {{64, 0}, {1, 0}, {1, 1, 1, .5f}},
                             {{64, 64}, {1, 1}, {1, 1, 1, .5f}}, {{0, 0}, {0, 0}, {1, 1, 1, .5f}},
                             {{64, 64}, {1, 1}, {1, 1, 1, .5f}}, {{0, 64}, {0, 1}, {1, 1, 1, .5f}}};
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] >= 126 && pixel[0] <= 129 && pixel[2] >= 126 && pixel[2] <= 129);
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(batch.capacity >= sizeof(quad));
    const Viewport clip{16, 16, 32, 32}, invalid_clip{0, 0, -1, 0};
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(!batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err, BlendMode::opaque,
                        &invalid_clip));
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err, BlendMode::opaque, &clip));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] == 255 && pixel[2] == 0);
    CHECK(read_rgba({8, 8, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] == 0 && pixel[2] == 255);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(batch2d_draw(&batch, texture.id, quad, 6, 64, 64, {0, 0, 64, 64}, &err, BlendMode::additive));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] >= 126 && pixel[0] <= 129 && pixel[2] == 255);
    // 10,000 sprites, same texture, exactly one GPU draw. Last sprite touches the pixel tested.
    const size_t count = 10000;
    auto *large = static_cast<Vertex2D *>(malloc(count * sizeof(quad)));
    CHECK(large);
    for (size_t i = 0; i < count; ++i)
        for (size_t j = 0; j < 6; ++j) {
            large[i * 6 + j] = quad[j];
            if (i + 1 != count)
                large[i * 6 + j].position[0] -= 128;
        }
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(batch2d_draw(&batch, texture.id, large, count * 6, 64, 64, {0, 0, 64, 64}, &err));
    CHECK(read_rgba({32, 32, 1, 1}, pixel, 4, &err));
    CHECK(pixel[0] >= 126 && pixel[0] <= 129 && pixel[2] >= 126 && pixel[2] <= 129);
    free(large);
    CHECK(!read_rgba({0, 0, 64, 64}, pixel, 4, &err));
    printf("Veingine GPU: %s; indexed 3D, interpolation, 2D texture alpha, offscreen and rejection checks "
           "passed\n",
           render_device_name());
    batch2d_destroy(&batch);
    texture_destroy(&texture);
    shader_destroy(&ui);
    mesh_destroy(&mesh);
    shader_destroy(&program);
    target_destroy(&target);
    window_close(&w);
}
