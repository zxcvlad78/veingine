#include "veingine/renderer2d/instances.hpp"
#include "draw.hpp"
#include "instance_shader.hpp"
#include "instance_slots.hpp"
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
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;

bool sprite_instance_batch_create(SpriteInstanceBatch *out, RenderError *e,uint32_t texture_slots) {
    if (!out || out->vao || out->vbo || out->program || out->slots.program || out->slots.vbo || out->slots.count)
        return render_fail(e, "invalid sprite batch");
    if(!detail::sprite_slots_supported(texture_slots,e))return false;
    char vs[detail::sprite_vertex_capacity]{};
    detail::sprite_vertex_source(vs,false);
    const char *fs = R"(#version 330 core
in vec2 uv;in vec4 tint;uniform sampler2D atlas;out vec4 fragment;
void main(){fragment=texture(atlas,uv)*tint;})";
    SpriteInstanceBatch b{};
    if (!shader_link_source(vs, fs, &b.program, e))
        return false;
    b.viewport_uniform = glGetUniformLocation(b.program, "viewport");
    b.texture_uniform = glGetUniformLocation(b.program, "atlas");
    const bool uniforms_ok = gl_ok(e, "sprite uniforms");
    if (!uniforms_ok || b.viewport_uniform < 0 || b.texture_uniform < 0) {
        if (uniforms_ok)
            render_fail(e, "sprite shader missing uniforms");
        sprite_instance_batch_destroy(&b);
        return false;
    }
    glGenVertexArrays(1, &b.vao);
    glGenBuffers(1, &b.vbo);
    if (!b.vao || !b.vbo) {
        if (gl_ok(e, "sprite buffer generation"))
            render_fail(e, "sprite buffer generation failed");
        sprite_instance_batch_destroy(&b);
        return false;
    }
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
    if(texture_slots>1&&!detail::sprite_slots_create(&b,texture_slots,e)){
        sprite_instance_batch_destroy(&b);
        return false;
    }
    *out = b;
    return true;
}
void sprite_instance_batch_destroy(SpriteInstanceBatch *b) {
    if (!b)
        return;
    detail::sprite_slots_destroy(&b->slots);
    if (b->vbo)
        glDeleteBuffers(1, &b->vbo);
    if (b->vao)
        glDeleteVertexArrays(1, &b->vao);
    shader_destroy(&b->program);
    *b = {};
}
bool sprite_instance_batch_draw(SpriteInstanceBatch *b, uint32_t tex, const SpriteInstance *instances,
                                size_t count, int w, int h, Viewport v, BlendMode blend, RenderError *e) {
    if (!b || !b->vao || !b->vbo || !b->program || !tex || w <= 0 || h <= 0 ||
        !detail::draw_valid(v, blend) || count > INT_MAX ||
        count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(SpriteInstance) || (count && !instances))
        return render_fail(e, "invalid sprite instance draw");
    if (!gl_begin(e))
        return false;
    detail::draw_setup(v, blend, nullptr, b->program, tex, b->vao, b->vbo, b->viewport_uniform,
                       b->texture_uniform, w, h);
    const bool uploaded = buffer_upload(GL_ARRAY_BUFFER, instances, count * sizeof(SpriteInstance),
                                        &b->capacity, BufferUsage::stream, e);
    if (uploaded && count)
        glDrawArraysInstanced(GL_TRIANGLES, 0, 6, static_cast<GLsizei>(count));
    detail::draw_finish();
    return uploaded && gl_ok(e, "sprite instance draw");
}
} // namespace veingine::renderer2d
