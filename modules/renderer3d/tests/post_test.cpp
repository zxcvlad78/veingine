#include "veingine/graphics/shader.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/post.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace r = veingine::renderer3d;
namespace g = veingine::graphics;
namespace p = veingine::platform;
static g::RenderError error{};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "post GPU: %s (%s)\n", label, error.message);
        exit(1);
    }
}
constexpr int size = 128;
static void read(const g::RenderTarget &t, unsigned char *pixels) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, t.framebuffer);
    glReadPixels(0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    check(glGetError() == GL_NO_ERROR, "read display");
}
static int get(const unsigned char *pixels, int x, int y, int c = 0) {
    return pixels[(y * size + x) * 4 + c];
}
static int expected(float x) {
    x = fminf((x * (2.51f * x + .03f)) / (x * (2.43f * x + .59f) + .14f), 1);
    const float y = x <= .0031308f ? 12.92f * x : 1.055f * powf(x, 1 / 2.4f) - .055f;
    return int(lroundf(y * 255));
}
int main() {
    p::Window window{};
    p::WindowError we{};
    check(p::window_open(&window, {"HDR post regression", size, size, 3, 3, 0, true, false}, &we),
          we.message);
    g::RenderTarget hdr{}, out{};
    check(g::target_create(&hdr, size, size, g::TargetColorFormat::rgba16f, true, g::TextureFilter::linear,
                           &error) &&
              g::target_create(&out, size, size, true, false, g::TextureFilter::nearest, &error),
          "targets");
    auto *post = r::post_create(&error);
    check(post, "post creation");
    GLuint geometry{}, vao{};
    const char *fs = R"(#version 330 core
uniform vec3 radiance;out vec4 color;void main(){ color=vec4(radiance,1.); }
)";
    // Two triangles per real rectangle, no synthetic depth pixels.
    const char *quad_vs = R"(#version 330 core
uniform mat4 projection;uniform vec4 rect;uniform float z;
void main(){const vec2 v[6]=vec2[6](vec2(0,0),vec2(1,0),vec2(1,1),vec2(0,0),vec2(1,1),vec2(0,1));gl_Position=projection*vec4(mix(rect.xy,rect.zw,v[gl_VertexID]),z,1.);}
)";
    check(g::shader_link_source(quad_vs, fs, &geometry, &error), "geometry shader");
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    r::Matrix4 projection{};
    check(r::projection_orthographic(&projection, -2, 2, -2, 2, .1f, 20), "ortho projection");
    g::target_bind(&hdr);
    glViewport(0, 0, size, size);
    glClearColor(.25f, .25f, .25f, 1);
    glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glUseProgram(geometry);
    glUniformMatrix4fv(glGetUniformLocation(geometry, "projection"), 1, GL_FALSE, projection.values);
    const GLint rect = glGetUniformLocation(geometry, "rect"), z = glGetUniformLocation(geometry, "z"),
                radiance = glGetUniformLocation(geometry, "radiance");
    glUniform4f(rect, -1.7f, -1.7f, 1.7f, 1.7f);
    glUniform1f(z, -4);
    glUniform3f(radiance, .25f, 1.2f, 3.0f);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glUniform4f(rect, .1f, -.7f, .9f, .7f);
    glUniform1f(z, -3.65f);
    glUniform3f(radiance, .25f, 1.2f, 3.0f);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    check(glGetError() == GL_NO_ERROR, "actual depth geometry");
    // Verify HDR source does preserve >1.
    float src[4]{};
    glReadPixels(20, 64, 1, 1, GL_RGBA, GL_FLOAT, src);
    check(src[2] > 2.9f, "HDR radiance not clamped");
    // Restore hostile prior GL state, including explicit sRGB enable.
    glEnable(GL_FRAMEBUFFER_SRGB);
    glEnable(GL_RASTERIZER_DISCARD);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 1, 1);
    glEnablei(GL_BLEND, 0);
    glColorMaski(0, GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glActiveTexture(GL_TEXTURE3);
    glViewport(3, 4, 50, 60);
    const r::PostSettings off{1, 1, 1, .005f, 0};
    check(r::post_draw(post, hdr, &out, size, size, projection, off, &error), "HDR post, AO disabled");
    GLint viewport[4]{}, active{}, program{}, binding{};
    GLboolean mask[4]{};
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &binding);
    glGetBooleani_v(GL_COLOR_WRITEMASK, 0, mask);
    check(glIsEnabled(GL_FRAMEBUFFER_SRGB) && glIsEnabled(GL_RASTERIZER_DISCARD) &&
              glIsEnabled(GL_SCISSOR_TEST) && glIsEnabledi(GL_BLEND, 0) && viewport[0] == 3 &&
              viewport[3] == 60 && active == GL_TEXTURE3 && GLuint(program) == geometry &&
              GLuint(binding) == vao && !mask[0] && mask[1] && !mask[2] && mask[3],
          "GL state restoration");
    unsigned char before[size * size * 4]{}, after[size * size * 4]{};
    read(out, before);
    for (int c = 0; c < 3; ++c)
        check(abs(get(before, 20, 64, c) - expected(src[c])) <= 2, "ACES+sRGB expected output");
    check(get(before, 20, 64, 1) < get(before, 20, 64, 2), "HDR highlights remain differentiated");
    auto on = off;
    on.ao_samples = 32;
    check(r::post_draw(post, hdr, &out, size, size, projection, on, &error), "AO geometry pass");
    read(out, after);
    int contact = 0;
    for (int y = 44; y < 84; ++y)
        for (int x = 52; x < 66; ++x) {
            int d = get(before, x, y) - get(after, x, y);
            if (d > contact)
                contact = d;
        }
    check(contact >= 3, "contact geometry darkens receiver");
    check(get(before, 15, 64) == get(after, 15, 64) && get(before, 0, 0) == get(after, 0, 0),
          "distant plane and background unchanged");
    printf("HDR RGB %.3f %.3f %.3f -> %d %d %d; contact darkening %d levels\n", src[0], src[1], src[2],
           get(before, 20, 64, 0), get(before, 20, 64, 1), get(before, 20, 64, 2), contact);
    // Three ground-world mask texels, sampled from actual reconstructed depth.
    const uint8_t darkness[]{255,160,0};
    g::Texture fog{};
    check(g::texture_create(&fog,3,1,g::TextureFormat::mask8,g::TextureFilter::linear,darkness,&error),"mask create");
    r::GroundMask ground{fog,{},-1.5f,-5.f,3.f,2.f};
    check(r::view_look_at(&ground.view,{0,0,0},{0,0,-1},{0,1,0}),"mask view");
    auto masked=off;masked.ground_mask=&ground;
    check(r::post_draw(post,hdr,&out,size,size,projection,masked,&error),"world mask draw");
    read(out,after);
    check(get(after,31,64)<=5&&get(after,64,64)>10&&get(after,64,64)<get(before,64,64)&&
          abs(get(after,96,64)-get(before,96,64))<=2,"hidden, explored and visible ground pixels");
    // Hostile pixel-store state and wrong extent: update restores state and
    // invalid byte length does not touch the previous texture.
    glPixelStorei(GL_UNPACK_ALIGNMENT,8);glPixelStorei(GL_UNPACK_ROW_LENGTH,7);
    const uint8_t revealed[]{0,0,0};
    check(!g::texture_update(fog,revealed,2,&error)&&g::texture_update(fog,revealed,3,&error),"mask byte extent/update");
    GLint row{},alignment{};glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row);glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
    check(row==7&&alignment==8,"mask upload pixel state restoration");
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    check(r::post_draw(post,hdr,&out,size,size,projection,masked,&error),"reveal redraw");
    read(out,after);
    check(abs(get(after,31,64)-get(before,31,64))<=2,"revealed pixel matches original");
    g::texture_destroy(&fog);
    auto bad = on;
    bad.ao_samples = 33;
    check(!r::post_draw(post, hdr, &out, size, size, projection, bad, &error), "sample bound");
    check(!r::post_draw(post, hdr, &hdr, size, size, projection, on, &error), "feedback rejected");
    glEnable(0xdead);
    check(!r::post_draw(post, hdr, &out, size, size, projection, on, &error), "pending caller GL error");
    check(r::post_draw(post, hdr, &out, size, size, projection, on, &error), "retry");
    r::post_destroy(post);
    g::shader_destroy(&geometry);
    glDeleteVertexArrays(1, &vao);
    g::target_destroy(&out);
    g::target_destroy(&hdr);
    p::window_close(&window);
}
