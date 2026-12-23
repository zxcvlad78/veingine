#pragma once
#include <GL/glew.h>
namespace veingine::graphics::detail {
// Shared screen-space filled-triangle state for sprite and UI passes. Caller
// selects target/color encoding (GL_FRAMEBUFFER_SRGB), viewport, blend and
// scissor policy. A foreign sampler must never override texture-owned sampling.
inline void raster2d_setup(){
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_RASTERIZER_DISCARD);
    glDisable(GL_COLOR_LOGIC_OP);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
    glBindSampler(0,0);
}
} // namespace veingine::graphics::detail
