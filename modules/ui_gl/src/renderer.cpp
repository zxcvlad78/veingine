#include "veingine/ui_gl/renderer.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include <limits.h>
#include <math.h>

namespace veingine::ui_gl {
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;
bool ui_gl_create(UiGlRenderer *out, graphics::RenderError *e) {
    if (!out || out->program || out->vao || out->vbo)
        return render_fail(e, "invalid UI renderer");
    const char *vertex = R"(#version 330 core
layout(location=0) in vec2 point;layout(location=1) in vec2 texcoord;layout(location=2) in vec4 color;
uniform vec2 viewport;out vec2 uv;out vec4 tint;
void main(){gl_Position=vec4(point.x/viewport.x*2-1,1-point.y/viewport.y*2,0,1);uv=texcoord;tint=color;})";
    const char *fragment = R"(#version 330 core
in vec2 uv;in vec4 tint;uniform sampler2D atlas;out vec4 fragment;
void main(){fragment=texture(atlas,uv)*tint;})";
    UiGlRenderer r{};
    if (!graphics::shader_link_source(vertex, fragment, &r.program, e))
        return false;
    r.viewport_uniform = glGetUniformLocation(r.program, "viewport");
    r.texture_uniform = glGetUniformLocation(r.program, "atlas");
    const bool uniforms_ok = gl_ok(e, "UI uniform locations");
    if (r.viewport_uniform < 0 || r.texture_uniform < 0 || !uniforms_ok) {
        ui_gl_destroy(&r);
        if (uniforms_ok)
            render_fail(e, "UI shader missing uniforms");
        return false;
    }
    glGenVertexArrays(1, &r.vao);
    glGenBuffers(1, &r.vbo);
    if (!r.vao || !r.vbo) {
        if (gl_ok(e, "UI buffer generation"))
            render_fail(e, "UI buffer generation failed");
        ui_gl_destroy(&r);
        return false;
    }
    glBindVertexArray(r.vao);
    glBindBuffer(GL_ARRAY_BUFFER, r.vbo);
    graphics::detail::attribute(0, 2, sizeof(ui::UiVertex), offsetof(ui::UiVertex, position));
    graphics::detail::attribute(1, 2, sizeof(ui::UiVertex), offsetof(ui::UiVertex, uv));
    graphics::detail::attribute(2, 4, sizeof(ui::UiVertex), offsetof(ui::UiVertex, color));
    if (!gl_ok(e, "UI renderer creation")) {
        ui_gl_destroy(&r);
        return false;
    }
    *out = r;
    return true;
}
void ui_gl_destroy(UiGlRenderer *r) {
    if (!r)
        return;
    if (r->vbo)
        glDeleteBuffers(1, &r->vbo);
    if (r->vao)
        glDeleteVertexArrays(1, &r->vao);
    graphics::shader_destroy(&r->program);
    *r = {};
}
static bool valid_clip(ui::UiRect r) {
    return isfinite(r.x) && isfinite(r.y) && isfinite(r.width) && isfinite(r.height) && r.width >= 0 &&
           r.height >= 0 && isfinite(r.x + r.width) && isfinite(r.y + r.height);
}
static int scaled(double x, int logical, int physical, bool ceil_value) {
    double n = fmin(physical, fmin(fmax(x, 0), logical) * physical / logical);
    return int(ceil_value ? ceil(n) : floor(n));
}
bool ui_gl_draw(UiGlRenderer *r, const ui::UiDrawData &data, int w, int h, graphics::Viewport v,
                graphics::RenderError *e) {
    if (!r || !r->program || !r->vao || !r->vbo || w <= 0 || h <= 0 || v.width <= 0 || v.height <= 0 ||
        int64_t(v.x) + v.width > INT_MAX || int64_t(v.y) + v.height > INT_MAX ||
        data.vertex_count > INT_MAX ||
        size_t(data.vertex_count) > size_t(PTRDIFF_MAX) / sizeof(ui::UiVertex) ||
        data.command_count > data.vertex_count / 3 || (data.vertex_count && !data.vertices) ||
        (data.command_count && !data.commands))
        return render_fail(e, "invalid UI frame");
    uint32_t expected = 0;
    for (uint32_t i = 0; i < data.command_count; ++i) {
        const auto &cmd = data.commands[i];
        if (!cmd.texture || cmd.first != expected || !cmd.count || cmd.count % 3 ||
            cmd.count > data.vertex_count - expected || !valid_clip(cmd.clip))
            return render_fail(e, "invalid UI command");
        expected += cmd.count;
    }
    if (expected != data.vertex_count)
        return render_fail(e, "unreferenced UI vertices");
    if (!expected)
        return true;
    if (!gl_begin(e))
        return false;
    glViewport(v.x, v.y, v.width, v.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    // UI uses filled triangles, independent of stencil/wireframe/depth-only
    // passes and any rasterizer-discard setup used earlier in the frame.
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_RASTERIZER_DISCARD);
    glDisable(GL_COLOR_LOGIC_OP);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);
    glUseProgram(r->program);
    glUniform2f(r->viewport_uniform, float(w), float(h));
    glUniform1i(r->texture_uniform, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0); // UI textures supply their own filtering/wrap state.
    glBindVertexArray(r->vao);
    glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
    const bool uploaded = graphics::detail::buffer_upload(GL_ARRAY_BUFFER, data.vertices,
                                                          size_t(data.vertex_count) * sizeof(ui::UiVertex),
                                                          &r->capacity, graphics::BufferUsage::stream, e);
    if (uploaded) {
        uint32_t last = 0;
        for (uint32_t i = 0; i < data.command_count; ++i) {
            const auto &cmd = data.commands[i];
            const auto &clip = cmd.clip;
            if (clip.width == 0 || clip.height == 0)
                continue;
            int left = scaled(clip.x, w, v.width, false),
                right = scaled(double(clip.x) + clip.width, w, v.width, true),
                top = scaled(clip.y, h, v.height, false),
                bottom = scaled(double(clip.y) + clip.height, h, v.height, true);
            if (left >= right || top >= bottom)
                continue;
            glScissor(v.x + left, v.y + v.height - bottom, right - left, bottom - top);
            if (last != cmd.texture) {
                glBindTexture(GL_TEXTURE_2D, cmd.texture);
                last = cmd.texture;
            }
            glDrawArrays(GL_TRIANGLES, GLint(cmd.first), GLsizei(cmd.count));
        }
    }
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    return uploaded && gl_ok(e, "UI draw");
}
} // namespace veingine::ui_gl
