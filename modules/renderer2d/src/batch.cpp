#include "veingine/renderer2d/batch.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include <limits.h>
namespace veingine::renderer2d {
using graphics::BufferUsage;
using graphics::RenderError;
using graphics::Viewport;
using graphics::detail::attribute;
using graphics::detail::buffer_upload;
using graphics::detail::error;
using graphics::detail::gl_ok;

bool batch2d_create(Batch2D *b, uint32_t program, RenderError *e) {
    if (!b || b->vao || !program)
        return error(e, "invalid batch");
    b->program = program;
    b->viewport_uniform = glGetUniformLocation(program, "viewport");
    b->texture_uniform = glGetUniformLocation(program, "atlas");
    if (b->viewport_uniform < 0 || b->texture_uniform < 0)
        return error(e, "batch shader missing uniforms");
    glGenVertexArrays(1, &b->vao);
    glGenBuffers(1, &b->vbo);
    glBindVertexArray(b->vao);
    glBindBuffer(GL_ARRAY_BUFFER, b->vbo);
    attribute(0, 2, sizeof(Vertex2D), offsetof(Vertex2D, position));
    attribute(1, 2, sizeof(Vertex2D), offsetof(Vertex2D, uv));
    attribute(2, 4, sizeof(Vertex2D), offsetof(Vertex2D, color));
    if (!gl_ok(e, "batch creation")) {
        batch2d_destroy(b);
        return false;
    }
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
    if (!b || !b->vao || !tex || w <= 0 || h <= 0 || v.width <= 0 || v.height <= 0 || count > INT_MAX ||
        count > static_cast<size_t>(PTRDIFF_MAX) / sizeof(Vertex2D) || (count && !vertices))
        return error(e, "invalid 2D batch");
    if (blend != BlendMode::alpha && blend != BlendMode::opaque && blend != BlendMode::additive)
        return error(e, "invalid blend mode");
    if (clip && (clip->width < 0 || clip->height < 0))
        return error(e, "invalid clip rectangle");
    glViewport(v.x, v.y, v.width, v.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    if (clip) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(clip->x, clip->y, clip->width, clip->height);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    if (blend == BlendMode::opaque)
        glDisable(GL_BLEND);
    else {
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, blend == BlendMode::alpha ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE, GL_ONE,
                            blend == BlendMode::alpha ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE);
    }
    glUseProgram(b->program);
    glUniform2f(b->viewport_uniform, static_cast<float>(w), static_cast<float>(h));
    glUniform1i(b->texture_uniform, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(b->vao);
    glBindBuffer(GL_ARRAY_BUFFER, b->vbo);
    const bool uploaded = buffer_upload(GL_ARRAY_BUFFER, vertices, count * sizeof(Vertex2D), &b->capacity,
                                        BufferUsage::stream, e);
    if (uploaded && count)
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(count));
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    return uploaded && gl_ok(e, "2D batch");
}
} // namespace veingine::renderer2d
