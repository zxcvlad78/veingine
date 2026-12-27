#include "alpha_pass.hpp"
#include "veingine/graphics/detail/gl.hpp"

using veingine::graphics::RenderError;
using veingine::graphics::detail::gl_ok;

namespace veingine::renderer3d::detail {
namespace {
AlphaBlendApi alpha_blend_api(){
    // GLEW's experimental loader exposes resolvable symbols even when the
    // current context does not advertise their version or extension.
    GLint major{};glGetIntegerv(GL_MAJOR_VERSION,&major);
    if(major>=4&&glBlendEquationSeparatei&&glBlendFuncSeparatei)return AlphaBlendApi::core;
    if(glBlendEquationSeparateiARB&&glBlendFuncSeparateiARB&&glewGetExtension("GL_ARB_draw_buffers_blend"))
        return AlphaBlendApi::arb;
    return AlphaBlendApi::shared;
}
void alpha_equation(AlphaBlendApi api,GLenum rgb,GLenum a){
    if(api==AlphaBlendApi::core)glBlendEquationSeparatei(0,rgb,a);
    else if(api==AlphaBlendApi::arb)glBlendEquationSeparateiARB(0,rgb,a);
    else glBlendEquationSeparate(rgb,a);
}
void alpha_factors(AlphaBlendApi api,GLenum sr,GLenum dr,GLenum sa,GLenum da){
    if(api==AlphaBlendApi::core)glBlendFuncSeparatei(0,sr,dr,sa,da);
    else if(api==AlphaBlendApi::arb)glBlendFuncSeparateiARB(0,sr,dr,sa,da);
    else glBlendFuncSeparate(sr,dr,sa,da);
}
} // namespace
void alpha_blend_begin(AlphaBlendState &s,GLenum source_alpha,GLenum destination_alpha){
    if(s.active)return;
    s.active=true;s.api=alpha_blend_api();
    s.blend=glIsEnabledi(GL_BLEND,0);s.depth=glIsEnabled(GL_DEPTH_TEST);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&s.write);
    // glGetIntegerv returns buffer-zero factors for both shared and indexed state.
    glGetIntegerv(GL_BLEND_SRC_RGB,&s.src_rgb);glGetIntegerv(GL_BLEND_DST_RGB,&s.dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&s.src_a);glGetIntegerv(GL_BLEND_DST_ALPHA,&s.dst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&s.eq_rgb);glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&s.eq_a);
    glEnablei(GL_BLEND,0);glEnable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);
    alpha_equation(s.api,GL_FUNC_ADD,GL_FUNC_ADD);
    alpha_factors(s.api,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,source_alpha,destination_alpha);
}
bool alpha_blend_end(AlphaBlendState &s,RenderError *error){
    if(!s.active)return true;
    alpha_factors(s.api,GLenum(s.src_rgb),GLenum(s.dst_rgb),GLenum(s.src_a),GLenum(s.dst_a));
    alpha_equation(s.api,GLenum(s.eq_rgb),GLenum(s.eq_a));glDepthMask(s.write);
    if(!s.blend)glDisablei(GL_BLEND,0);
    if(!s.depth)glDisable(GL_DEPTH_TEST);
    s.active=false;
    return gl_ok(error,"alpha blend state restore");
}
} // namespace veingine::renderer3d::detail
