#include "veingine/renderer3d/post.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include <math.h>
#include <stdlib.h>
namespace veingine::renderer3d {
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;
namespace {
constexpr GLenum caps[]{
    GL_DEPTH_TEST,         GL_CULL_FACE,        GL_SCISSOR_TEST,   GL_STENCIL_TEST,
    GL_RASTERIZER_DISCARD, GL_FRAMEBUFFER_SRGB, GL_COLOR_LOGIC_OP, GL_SAMPLE_ALPHA_TO_COVERAGE,
    GL_SAMPLE_COVERAGE,    GL_SAMPLE_MASK,      GL_DITHER};
constexpr size_t cap_count = sizeof(caps) / sizeof(caps[0]);
struct State {
    GLint draw{}, read{}, program{}, vao{}, viewport[4]{}, active{}, texture[3]{}, sampler[3]{}, polygon[2]{};
    GLboolean enabled[cap_count]{}, mask[4]{}, blend{};
    GLint clip_count{};
    uint64_t clip_mask{};
};
bool capture(State &s, graphics::RenderError *e) {
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s.draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &s.read);
    glGetIntegerv(GL_CURRENT_PROGRAM, &s.program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s.vao);
    glGetIntegerv(GL_VIEWPORT, s.viewport);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &s.active);
    glGetIntegerv(GL_POLYGON_MODE, s.polygon);
    glGetBooleani_v(GL_COLOR_WRITEMASK, 0, s.mask);
    s.blend = glIsEnabledi(GL_BLEND, 0);
    for (size_t i = 0; i < cap_count; ++i)
        s.enabled[i] = glIsEnabled(caps[i]);
    glGetIntegerv(GL_MAX_CLIP_DISTANCES, &s.clip_count);
    if (!gl_ok(e, "post state capture"))
        return false;
    if (s.clip_count < 0 || s.clip_count > 64)
        return render_fail(e, "unsupported clip distances");
    for (GLint i = 0; i < s.clip_count; ++i)
        if (glIsEnabled(GL_CLIP_DISTANCE0 + GLenum(i)))
            s.clip_mask |= UINT64_C(1) << i;
    for (unsigned i = 0; i < 3; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.texture[i]);
        glGetIntegerv(GL_SAMPLER_BINDING, &s.sampler[i]);
    }
    glActiveTexture(GLenum(s.active));
    return gl_ok(e, "post texture state capture");
}
void setup(const State &s, const graphics::RenderTarget *target, int w, int h) {
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target ? target->framebuffer : 0);
    glViewport(0, 0, w, h);
    for (auto cap : caps)
        glDisable(cap);
    glDisablei(GL_BLEND, 0);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    for (GLint i = 0; i < s.clip_count; ++i)
        if (s.clip_mask & (UINT64_C(1) << i))
            glDisable(GL_CLIP_DISTANCE0 + GLenum(i));
}
bool restore(const State &s, graphics::RenderError *e) {
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(s.draw));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(s.read));
    glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
    glUseProgram(GLuint(s.program));
    glBindVertexArray(GLuint(s.vao));
    for (unsigned i = 0; i < 3; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, GLuint(s.texture[i]));
        glBindSampler(i, GLuint(s.sampler[i]));
    }
    glActiveTexture(GLenum(s.active));
    glPolygonMode(GL_FRONT_AND_BACK, GLenum(s.polygon[0]));
    glColorMaski(0, s.mask[0], s.mask[1], s.mask[2], s.mask[3]);
    if (s.blend)
        glEnablei(GL_BLEND, 0);
    else
        glDisablei(GL_BLEND, 0);
    for (size_t i = 0; i < cap_count; ++i)
        if (s.enabled[i])
            glEnable(caps[i]);
        else
            glDisable(caps[i]);
    for (GLint i = 0; i < s.clip_count; ++i)
        if (s.clip_mask & (UINT64_C(1) << i))
            glEnable(GL_CLIP_DISTANCE0 + GLenum(i));
    return gl_ok(e, "post state restoration");
}
bool projection_valid(const Matrix4 &p) {
    const float *m = p.values;
    for (float x : p.values)
        if (!isfinite(x))
            return false;
    constexpr unsigned zeros[]{1, 2, 3, 4, 6, 7, 8, 9};
    for (unsigned i : zeros)
        if (m[i] != 0)
            return false;
    if (m[0] <= 0 || m[5] <= 0 || m[10] >= 0)
        return false;
    if (m[11] == -1 && m[15] == 0)
        return m[12] == 0 && m[13] == 0 && m[10] < -1 && m[14] < 0;
    return m[11] == 0 && m[15] == 1;
}
const char *vertex = R"(#version 330 core
out vec2 uv;
void main(){ vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2); uv=p; gl_Position=vec4(p*2.-1.,0.,1.); }
)";
const char *fragment = R"(#version 330 core
in vec2 uv;
out vec4 color;
uniform sampler2D hdr_color,scene_depth,ground_mask;
uniform mat4 mask_view;
uniform vec4 mask_extent;
uniform bool mask_enabled;
uniform mat4 projection;
uniform float exposure,ao_radius,ao_strength,ao_bias;
uniform int ao_samples;
// Standard OpenGL depth reconstruction in view space, both projection types.
vec3 reconstruct(vec2 q,float d){
    vec3 n=vec3(q*2.-1.,d*2.-1.);
    float z=(projection[3][2]-n.z*projection[3][3])/(n.z*projection[2][3]-projection[2][2]);
    float w=projection[2][3]*z+projection[3][3];
    return vec3((n.xy*w-projection[3].xy)/vec2(projection[0][0],projection[1][1]),z);
}
bool position_at(ivec2 p,ivec2 sz,out vec3 v){
    if(any(lessThan(p,ivec2(0)))||any(greaterThanEqual(p,sz)))return false;
    float d=texelFetch(scene_depth,p,0).r;
    if(d>=1.)return false;
    v=reconstruct((vec2(p)+.5)/vec2(sz),d);
    return true;
}
vec3 tangent(ivec2 p,ivec2 sz,ivec2 offset,vec3 center){
    vec3 a,b;
    bool aa=position_at(p+offset,sz,a),bb=position_at(p-offset,sz,b);
    if(aa&&(!bb||abs(a.z-center.z)<=abs(b.z-center.z)))return a-center;
    if(bb)return center-b;
    return vec3(0.);
}
// Finite-radius view-space obscurance: projected spiral samples of actual
// neighborhood depth, angular weighting above receiver's reconstructed normal.
// The depth-only screen-space approximation cannot see hidden geometry.
float obscurance(){
    if(ao_samples==0||ao_strength==0.)return 0.;
    ivec2 sz=textureSize(scene_depth,0),p=clamp(ivec2(uv*vec2(sz)),ivec2(0),sz-1);
    vec3 center;
    if(!position_at(p,sz,center))return 0.;
    vec3 n=cross(tangent(p,sz,ivec2(1,0),center),tangent(p,sz,ivec2(0,1),center));
    float nn=length(n);if(!(nn>0.))return 0.;n/=nn;
    vec2 pixel_radius=ao_radius*vec2(projection[0][0],projection[1][1])*vec2(sz)*.5/max(abs(projection[2][3]*center.z+projection[3][3]),1e-6);
    pixel_radius=min(pixel_radius,vec2(sz));
    float sum=0.;vec2 direction=vec2(1.,0.);
    // Golden-angle rotation gives deterministic spatially distributed disk samples.
    const mat2 rotation=mat2(-.737368878,.675490294,-.675490294,-.737368878);
    for(int i=0;i<ao_samples;++i){
        float r=sqrt((float(i)+.5)/float(ao_samples));
        ivec2 q=p+ivec2(round(direction*pixel_radius*r));direction=rotation*direction;
        vec3 sample_pos;if(!position_at(q,sz,sample_pos))continue;
        vec3 delta=sample_pos-center;float dist=length(delta);
        if(dist<=ao_bias||dist>=ao_radius)continue;
        float above=dot(n,delta)-ao_bias;
        sum+=max(above/dist,0.)*(1.-dist/ao_radius);
    }
    return clamp(sum/float(ao_samples)*ao_strength,0.,1.);
}
// ACES Filmic fitted luminance curve (Narkowicz, 2016).
// https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/
vec3 aces(vec3 x){ x=clamp(x,vec3(0.),vec3(65504.)); return clamp((x*(2.51*x+.03))/(x*(2.43*x+.59)+.14),0.,1.); }
vec3 srgb(vec3 x){return mix(1.055*pow(x,vec3(1./2.4))-.055,12.92*x,lessThanEqual(x,vec3(.0031308)));}
float ground_darkness(){
    if(!mask_enabled)return 0.;
    float d=texture(scene_depth,uv).r;
    if(d>=1.)return 0.;
    vec3 world=transpose(mat3(mask_view))*(reconstruct(uv,d)-mask_view[3].xyz);
    vec2 q=(world.xz-mask_extent.xy)/mask_extent.zw;
    if(any(lessThan(q,vec2(0.)))||any(greaterThanEqual(q,vec2(1.))))return 1.;
    return texture(ground_mask,q).a;
}
void main(){vec4 c=texture(hdr_color,uv);color=vec4(srgb(aces(max(c.rgb,0.)*(1.-obscurance())*exposure))*(1.-ground_darkness()),clamp(c.a,0.,1.));}
)";
} // namespace
struct PostPass {
    GLuint program{}, vao{}, sampler{};
    GLint color{}, depth{}, projection{}, exposure{}, radius{}, strength{}, bias{}, samples{}, mask{}, mask_view{}, mask_extent{}, mask_enabled{};
};
PostPass *post_create(graphics::RenderError *e) {
    if (!gl_begin(e))
        return nullptr;
    auto *p = static_cast<PostPass *>(calloc(1, sizeof(PostPass)));
    if (!p) {
        render_fail(e, "post allocation");
        return nullptr;
    }
    if (!graphics::shader_link_source(vertex, fragment, &p->program, e)) {
        post_destroy(p);
        return nullptr;
    }
    p->color = glGetUniformLocation(p->program, "hdr_color");
    p->depth = glGetUniformLocation(p->program, "scene_depth");
    p->projection = glGetUniformLocation(p->program, "projection");
    p->exposure = glGetUniformLocation(p->program, "exposure");
    p->radius = glGetUniformLocation(p->program, "ao_radius");
    p->strength = glGetUniformLocation(p->program, "ao_strength");
    p->bias = glGetUniformLocation(p->program, "ao_bias");
    p->samples = glGetUniformLocation(p->program, "ao_samples");
    p->mask=glGetUniformLocation(p->program,"ground_mask");
    p->mask_view=glGetUniformLocation(p->program,"mask_view");
    p->mask_extent=glGetUniformLocation(p->program,"mask_extent");
    p->mask_enabled=glGetUniformLocation(p->program,"mask_enabled");
    glGenVertexArrays(1, &p->vao);
    glGenSamplers(1, &p->sampler);
    glSamplerParameteri(p->sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(p->sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(p->sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(p->sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(p->sampler, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    if (!gl_ok(e, "post create") || !p->vao || !p->sampler || p->color < 0 || p->depth < 0 ||
        p->projection < 0 || p->exposure < 0 || p->radius < 0 || p->strength < 0 || p->bias < 0 ||
        p->samples < 0 || p->mask<0 || p->mask_view<0 || p->mask_extent<0 || p->mask_enabled<0) {
        post_destroy(p);
        return nullptr;
    }
    return p;
}
void post_destroy(PostPass *p) {
    if (!p)
        return;
    if (p->sampler)
        glDeleteSamplers(1, &p->sampler);
    if (p->vao)
        glDeleteVertexArrays(1, &p->vao);
    graphics::shader_destroy(&p->program);
    free(p);
}
bool post_draw(PostPass *p, const graphics::RenderTarget &hdr, const graphics::RenderTarget *dst, int w,
               int h, const Matrix4 &projection, const PostSettings &settings, graphics::RenderError *e) {
    if (!p || !hdr.framebuffer || !hdr.color || !hdr.depth || hdr.width <= 0 || hdr.height <= 0 ||
        hdr.color_format != graphics::TargetColorFormat::rgba16f || w <= 0 || h <= 0 ||
        (dst && (!dst->framebuffer || !dst->color ||
                 dst->color_format != graphics::TargetColorFormat::rgba8 || dst->width != w ||
                 dst->height != h || dst->framebuffer == hdr.framebuffer || dst->color == hdr.color ||
                 dst->color == hdr.depth || dst->depth == hdr.color || dst->depth == hdr.depth)) ||
        !projection_valid(projection) || !isfinite(settings.exposure) || settings.exposure <= 0 ||
        !isfinite(settings.ao_radius) || settings.ao_radius <= 0 || !isfinite(settings.ao_strength) ||
        settings.ao_strength < 0 || settings.ao_strength > 1 || !isfinite(settings.ao_bias) ||
        settings.ao_bias < 0 || settings.ao_bias >= settings.ao_radius || settings.ao_samples > 32)
        return render_fail(e, "invalid post target, projection or settings");
    const auto *mask=settings.ground_mask;
    if(mask){
        if(!mask->texture.id||mask->texture.format!=graphics::TextureFormat::mask8||
           mask->texture.width<=0||mask->texture.height<=0||mask->texture.id==hdr.depth||mask->texture.id==hdr.color||
           (dst&&(mask->texture.id==dst->color||mask->texture.id==dst->depth))||
           !isfinite(mask->min_x)||!isfinite(mask->min_z)||!isfinite(mask->width)||!isfinite(mask->depth)||
           !(mask->width>0)||!(mask->depth>0))return render_fail(e,"invalid ground mask");
        for(float v:mask->view.values)if(!isfinite(v))return render_fail(e,"invalid mask view");
        const auto *v=mask->view.values;
        if(v[3]!=0||v[7]!=0||v[11]!=0||v[15]!=1)return render_fail(e,"non-affine mask view");
        for(unsigned i=0;i<3;++i)for(unsigned j=i;j<3;++j){
            double dot=0;for(unsigned k=0;k<3;++k)dot+=double(v[i*4+k])*v[j*4+k];
            if(fabs(dot-double(i==j))>1e-4)return render_fail(e,"non-rigid mask view");
        }
    }
    if (!gl_begin(e))
        return false;
    State state{};
    if (!capture(state, e))
        return false;
    setup(state, dst, w, h);
    bool ok = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        glUseProgram(p->program);
        glBindVertexArray(p->vao);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, hdr.color);
        glBindSampler(0, p->sampler);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, hdr.depth);
        glBindSampler(1, p->sampler);
        glUniform1i(p->color, 0);
        glUniform1i(p->depth, 1);
        glUniformMatrix4fv(p->projection, 1, GL_FALSE, projection.values);
        glUniform1f(p->exposure, settings.exposure);
        glUniform1f(p->radius, settings.ao_radius);
        glUniform1f(p->strength, settings.ao_strength);
        glUniform1f(p->bias, settings.ao_bias);
        glUniform1i(p->samples, GLint(settings.ao_samples));
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D,mask?mask->texture.id:hdr.color);
        glBindSampler(2,p->sampler);
        glUniform1i(p->mask,2);
        glUniform1i(p->mask_enabled,mask!=nullptr);
        if(mask){
            glUniformMatrix4fv(p->mask_view,1,GL_FALSE,mask->view.values);
            glUniform4f(p->mask_extent,mask->min_x,mask->min_z,mask->width,mask->depth);
        }
        glDrawArrays(GL_TRIANGLES, 0, 3);
        ok = gl_ok(e, "post draw");
    } else
        render_fail(e, "incomplete post destination");
    return restore(state, e) && ok;
}
} // namespace veingine::renderer3d
