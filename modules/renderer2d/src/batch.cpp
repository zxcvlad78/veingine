#include "veingine/renderer2d/batch.hpp"
#include "draw.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include <limits.h>
namespace veingine::renderer2d {
using graphics::BufferUsage;
using graphics::RenderError;
using graphics::Viewport;
using graphics::detail::attribute;
using graphics::detail::buffer_upload;
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;

bool batch2d_create(Batch2D *b, uint32_t program, RenderError *e) {
    if (!b || b->vao || b->vbo || b->program || !program)
        return render_fail(e, "invalid batch");
    if (!gl_begin(e))
        return false;
    Batch2D next{};
    next.program = program;
    next.viewport_uniform = glGetUniformLocation(program, "viewport");
    next.texture_uniform = glGetUniformLocation(program, "atlas");
    if (!gl_ok(e, "batch uniforms"))
        return false;
    if (next.viewport_uniform < 0 || next.texture_uniform < 0)
        return render_fail(e, "batch shader missing uniforms");
    glGenVertexArrays(1, &next.vao);
    glGenBuffers(1, &next.vbo);
    if (!next.vao || !next.vbo) {
        if (gl_ok(e, "batch buffer generation"))
            render_fail(e, "batch buffer generation failed");
        batch2d_destroy(&next);
        return false;
    }
    glBindVertexArray(next.vao);
    glBindBuffer(GL_ARRAY_BUFFER, next.vbo);
    attribute(0, 2, sizeof(Vertex2D), offsetof(Vertex2D, position));
    attribute(1, 2, sizeof(Vertex2D), offsetof(Vertex2D, uv));
    attribute(2, 4, sizeof(Vertex2D), offsetof(Vertex2D, color));
    if (!gl_ok(e, "batch creation")) {
        batch2d_destroy(&next);
        return false;
    }
    *b = next;
    return true;
}
void batch2d_destroy(Batch2D *b) {
    if (b) {
        if (b->vbo)
            glDeleteBuffers(1, &b->vbo);
        if (b->vao)
            glDeleteVertexArrays(1, &b->vao);
        *b = {};
    }
}
bool batch2d_draw(Batch2D *b, uint32_t tex, const void *vertices, size_t count, int w, int h, Viewport v,
                  RenderError *e, BlendMode blend, const Viewport *clip) {
    if (!b || !b->vao || !b->vbo || !b->program || !tex || w <= 0 || h <= 0 || count > INT_MAX ||
        count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(Vertex2D) || (count && !vertices))
        return render_fail(e, "invalid 2D batch");
    if (!detail::draw_valid(v, blend))
        return render_fail(e, "invalid viewport or blend mode");
    if (clip && (clip->width < 0 || clip->height < 0))
        return render_fail(e, "invalid clip rectangle");
    if (!gl_begin(e))
        return false;
    detail::draw_setup(v, blend, clip, b->program, tex, b->vao, b->vbo, b->viewport_uniform,
                       b->texture_uniform, w, h);
    const bool uploaded = buffer_upload(GL_ARRAY_BUFFER, vertices, count * sizeof(Vertex2D), &b->capacity,
                                        BufferUsage::stream, e);
    if (uploaded && count)
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(count));
    detail::draw_finish();
    return uploaded && gl_ok(e, "2D batch");
}
} // namespace veingine::renderer2d
