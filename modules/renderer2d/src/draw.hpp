#pragma once
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/detail/raster2d.hpp"
#include "veingine/renderer2d/batch.hpp"

namespace veingine::renderer2d::detail {
inline bool draw_valid(graphics::Viewport viewport, BlendMode blend) {
    return viewport.width > 0 && viewport.height > 0 &&
           (blend == BlendMode::alpha || blend == BlendMode::opaque || blend == BlendMode::additive);
}
inline void draw_setup(graphics::Viewport v, BlendMode blend, const graphics::Viewport *clip,
                       uint32_t program, uint32_t texture, uint32_t vao, uint32_t vbo, int viewport_uniform,
                       int texture_uniform, int w, int h) {
    glViewport(v.x, v.y, v.width, v.height);
    graphics::detail::raster2d_setup();
    if (clip) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(clip->x, clip->y, clip->width, clip->height);
    } else
        glDisable(GL_SCISSOR_TEST);
    if (blend == BlendMode::opaque)
        glDisable(GL_BLEND);
    else {
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        const GLenum dest = blend == BlendMode::alpha ? GL_ONE_MINUS_SRC_ALPHA : GL_ONE;
        glBlendFuncSeparate(GL_SRC_ALPHA, dest, GL_ONE, dest);
    }
    glUseProgram(program);
    glUniform2f(viewport_uniform, static_cast<float>(w), static_cast<float>(h));
    glUniform1i(texture_uniform, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
}
inline void draw_finish() {
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
}
} // namespace veingine::renderer2d::detail
