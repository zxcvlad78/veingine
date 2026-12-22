#include "veingine/renderer2d/instances.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include <limits.h>
namespace veingine::renderer2d {
using graphics::BufferUsage;
using graphics::RenderError;
using graphics::shader_destroy;
using graphics::shader_link_source;
using graphics::Viewport;
using graphics::detail::attribute;
using graphics::detail::buffer_upload;
using graphics::detail::error;
using graphics::detail::gl_ok;

bool sprite_instance_batch_create(SpriteInstanceBatch *out, RenderError *e) {
    if (!out || out->vao || out->program)
        return error(e, "invalid sprite batch");
    const char *vs = R"(#version 330 core
layout(location=0) in vec2 origin;layout(location=1) in vec2 axis_x;
layout(location=2) in vec2 axis_y;layout(location=3) in vec2 uv_min;
layout(location=4) in vec2 uv_max;layout(location=5) in vec4 color;
uniform vec2 viewport;out vec2 uv;out vec4 tint;
const vec2 corners[6]=vec2[](vec2(0,0),vec2(1,0),vec2(1,1),vec2(0,0),vec2(1,1),vec2(0,1));
void main(){vec2 c=corners[gl_VertexID];vec2 p=origin+axis_x*c.x+axis_y*c.y;
gl_Position=vec4(p.x/viewport.x*2-1,1-p.y/viewport.y*2,0,1);uv=mix(uv_min,uv_max,c);tint=color;})";
    const char *fs = R"(#version 330 core
in vec2 uv;in vec4 tint;uniform sampler2D atlas;out vec4 fragment;
void main(){fragment=texture(atlas,uv)*tint;})";
    SpriteInstanceBatch b{};
    if (!shader_link_source(vs, fs, &b.program, e))
        return false;
    b.viewport_uniform = glGetUniformLocation(b.program, "viewport");
    b.texture_uniform = glGetUniformLocation(b.program, "atlas");
    glGenVertexArrays(1, &b.vao);
    glGenBuffers(1, &b.vbo);
    glBindVertexArray(b.vao);
    glBindBuffer(GL_ARRAY_BUFFER, b.vbo);
    const size_t offsets[] = {offsetof(SpriteInstance, origin), offsetof(SpriteInstance, axis_x),
                              offsetof(SpriteInstance, axis_y), offsetof(SpriteInstance, uv_min),
                              offsetof(SpriteInstance, uv_max), offsetof(SpriteInstance, color)};
    for (unsigned i = 0; i < 6; ++i) {
        attribute(i, i == 5 ? 4 : 2, sizeof(SpriteInstance), offsets[i]);
        glVertexAttribDivisor(i, 1);
    }
    if (!gl_ok(e, "sprite instance creation")) {
        sprite_instance_batch_destroy(&b);
        return false;
    }
    *out = b;
    return true;
}
void sprite_instance_batch_destroy(SpriteInstanceBatch *b) {
    if (!b)
        return;
    if (b->vbo)
        glDeleteBuffers(1, &b->vbo);
    if (b->vao)
        glDeleteVertexArrays(1, &b->vao);
    shader_destroy(&b->program);
    *b = {};
}
bool sprite_instance_batch_draw(SpriteInstanceBatch *b, uint32_t tex, const SpriteInstance *instances,
                                size_t count, int w, int h, Viewport v, BlendMode blend, RenderError *e) {
    if (!b || !b->vao || !tex || w <= 0 || h <= 0 || v.width <= 0 || v.height <= 0 || count > INT_MAX ||
        count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(SpriteInstance) || (count && !instances) ||
        (blend != BlendMode::alpha && blend != BlendMode::opaque && blend != BlendMode::additive))
        return error(e, "invalid sprite instance draw");
    glViewport(v.x, v.y, v.width, v.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    if (blend == BlendMode::opaque)
        glDisable(GL_BLEND);
    else {
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, blend == BlendMode::alpha ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE, GL_ONE,
                            blend == BlendMode::alpha ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
    }
    glUseProgram(b->program);
    glUniform2f(b->viewport_uniform, w, h);
    glUniform1i(b->texture_uniform, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(b->vao);
    glBindBuffer(GL_ARRAY_BUFFER, b->vbo);
    const bool uploaded = buffer_upload(GL_ARRAY_BUFFER, instances, count * sizeof(SpriteInstance),
                                        &b->capacity, BufferUsage::stream, e);
    if (uploaded && count)
        glDrawArraysInstanced(GL_TRIANGLES, 0, 6, static_cast<GLsizei>(count));
    glDisable(GL_BLEND);
    return uploaded && gl_ok(e, "sprite instance draw");
}
} // namespace veingine::renderer2d
