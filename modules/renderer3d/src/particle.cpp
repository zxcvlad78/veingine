#include "veingine/renderer3d/particle.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include "veingine/graphics/shader.hpp"
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>

namespace veingine::renderer3d {
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;
namespace {
const char *vertex=R"GLSL(#version 330 core
layout(location=0) in vec3 center;
layout(location=1) in vec3 shape;
layout(location=2) in vec4 atlas;
layout(location=3) in vec4 tint;
uniform mat4 vp;
uniform vec3 camera_right,camera_up;
out vec2 uv;
out vec4 color;
void main(){
    vec2 corner=vec2(float(gl_VertexID%2),float(gl_VertexID/2));
    vec2 q=(corner-.5)*shape.xy;
    float c=cos(shape.z),s=sin(shape.z);
    q=mat2(c,s,-s,c)*q;
    gl_Position=vp*vec4(center+camera_right*q.x+camera_up*q.y,1.);
    uv=mix(atlas.xy,atlas.zw,corner);color=tint;
}
)GLSL";
const char *fragment=R"GLSL(#version 330 core
uniform sampler2D sheet;
in vec2 uv;
in vec4 color;
out vec4 output_color;
void main(){
    vec4 texel=texture(sheet,uv);
    float a=texel.a*color.a;
    if(a<=0.)discard;
    output_color=vec4(texel.rgb*color.rgb,a);
}
)GLSL";
struct Record {ParticleSprite sprite; double depth; uint32_t index;};
static_assert(sizeof(ParticleSprite)==14*sizeof(float));
bool finite(Vec3 p){return isfinite(p.x)&&isfinite(p.y)&&isfinite(p.z);}
bool less(const Record &a,const Record &b){return a.depth!=b.depth?a.depth<b.depth:a.index>b.index;}
void swap(Record &a,Record &b){const auto tmp=a;a=b;b=tmp;}
void sort(Record *a,uint32_t n){
    // Build min heap and extract nearer records to the end. Exact tie-break
    // preserves caller order; no libc allocation or unstable alpha ordering.
    auto sift=[&](uint32_t root,uint32_t count){
        while(root<count/2){uint32_t child=root*2+1;
            if(child+1<count&&less(a[child+1],a[child]))++child;
            if(!less(a[child],a[root]))break;
            swap(a[root],a[child]);root=child;
        }
    };
    for(uint32_t i=n/2;i;--i)sift(i-1,n);
    for(uint32_t i=n;i>1;--i){swap(a[0],a[i-1]);sift(0,i-1);}
}
struct State {
    GLint program{},vao{},array{},active{},texture{},depth_func{},src_rgb{},dst_rgb{},src_a{},dst_a{},eq_rgb{},eq_a{};
    GLboolean blend{},depth{},cull{},write{};
};
void capture(State &s){
    glGetIntegerv(GL_CURRENT_PROGRAM,&s.program);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&s.vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&s.array);glGetIntegerv(GL_ACTIVE_TEXTURE,&s.active);
    glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D,&s.texture);
    glGetIntegerv(GL_DEPTH_FUNC,&s.depth_func);glGetBooleanv(GL_DEPTH_WRITEMASK,&s.write);
    glGetIntegerv(GL_BLEND_SRC_RGB,&s.src_rgb);glGetIntegerv(GL_BLEND_DST_RGB,&s.dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&s.src_a);glGetIntegerv(GL_BLEND_DST_ALPHA,&s.dst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&s.eq_rgb);glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&s.eq_a);
    s.blend=glIsEnabled(GL_BLEND);s.depth=glIsEnabled(GL_DEPTH_TEST);s.cull=glIsEnabled(GL_CULL_FACE);
}
void enable(GLenum c,GLboolean v){if(v)glEnable(c);else glDisable(c);}
void restore(const State &s){
    glUseProgram(GLuint(s.program));glBindVertexArray(GLuint(s.vao));glBindBuffer(GL_ARRAY_BUFFER,GLuint(s.array));
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,GLuint(s.texture));glActiveTexture(GLenum(s.active));
    glDepthFunc(GLenum(s.depth_func));glDepthMask(s.write);
    glBlendEquationSeparate(GLenum(s.eq_rgb),GLenum(s.eq_a));
    glBlendFuncSeparate(GLenum(s.src_rgb),GLenum(s.dst_rgb),GLenum(s.src_a),GLenum(s.dst_a));
    enable(GL_BLEND,s.blend);enable(GL_DEPTH_TEST,s.depth);enable(GL_CULL_FACE,s.cull);
}
}
struct ParticlePass {Record *records;uint32_t max,submitted,program,vao,vbo;GLint vp,right,up,sheet;};
bool particle_sprite_valid(const ParticleSprite &p){
    if(!finite(p.center)||!isfinite(p.width)||!isfinite(p.height)||p.width<=0||p.height<=0||!isfinite(p.rotation))return false;
    for(float v:p.uv)if(!isfinite(v)||v<0||v>1)return false;
    if(p.uv[0]>=p.uv[2]||p.uv[1]>=p.uv[3])return false;
    for(float v:p.color)if(!isfinite(v)||v<0)return false;
    return p.color[3]<=1;
}
ParticlePass *particle_pass_create(uint32_t max,graphics::RenderError *error){
    if(!max||max>INT_MAX||size_t(max)>size_t(PTRDIFF_MAX)/sizeof(Record))
        {render_fail(error,"invalid particle capacity");return nullptr;}
    if(!gl_begin(error))return nullptr;
    auto *p=static_cast<ParticlePass *>(calloc(1,sizeof(ParticlePass)));
    if(!p){render_fail(error,"particle allocation failed");return nullptr;}
    p->max=max;p->records=static_cast<Record *>(malloc(size_t(max)*sizeof(Record)));
    if(!p->records||!graphics::shader_link_source(vertex,fragment,&p->program,error)){
        particle_pass_destroy(p);return nullptr;}
    p->vp=glGetUniformLocation(p->program,"vp");p->right=glGetUniformLocation(p->program,"camera_right");
    p->up=glGetUniformLocation(p->program,"camera_up");p->sheet=glGetUniformLocation(p->program,"sheet");
    if(p->vp<0||p->right<0||p->up<0||p->sheet<0){render_fail(error,"particle shader uniforms");particle_pass_destroy(p);return nullptr;}
    GLint vao{},array{};glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array);
    glGenVertexArrays(1,&p->vao);glGenBuffers(1,&p->vbo);glBindVertexArray(p->vao);glBindBuffer(GL_ARRAY_BUFFER,p->vbo);
    glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(size_t(max)*sizeof(Record)),nullptr,GL_STREAM_DRAW);
    const size_t offsets[]{offsetof(ParticleSprite,center),offsetof(ParticleSprite,width),
                           offsetof(ParticleSprite,uv),offsetof(ParticleSprite,color)};
    const GLint widths[]{3,3,4,4};
    for(GLuint i=0;i<4;++i){
        glEnableVertexAttribArray(i);glVertexAttribPointer(i,widths[i],GL_FLOAT,GL_FALSE,sizeof(Record),
            reinterpret_cast<const void *>(offsetof(Record,sprite)+offsets[i]));glVertexAttribDivisor(i,1);
    }
    glBindVertexArray(GLuint(vao));glBindBuffer(GL_ARRAY_BUFFER,GLuint(array));
    if(!p->vao||!p->vbo||!gl_ok(error,"particle buffer setup")){particle_pass_destroy(p);return nullptr;}
    return p;
}
void particle_pass_destroy(ParticlePass *p){
    if(!p)return;
    if(p->vao)glDeleteVertexArrays(1,&p->vao);
    if(p->vbo)glDeleteBuffers(1,&p->vbo);
    graphics::shader_destroy(&p->program);free(p->records);free(p);
}
uint32_t particle_pass_submitted(const ParticlePass *p){return p?p->submitted:0;}
bool particle_pass_draw(ParticlePass *p,const graphics::Texture &atlas,const View3D &view,const Matrix4 &vp,
                        const ParticleSprite *sprites,uint32_t count,graphics::RenderError *error){
    if(!p)return render_fail(error,"invalid particle pass");
    p->submitted=0;
    if(!count)return true;
    if(count>p->max||!sprites||!atlas.id||atlas.width<=0||atlas.height<=0||
       (atlas.format!=graphics::TextureFormat::rgba8&&atlas.format!=graphics::TextureFormat::srgb8_alpha8))
        return render_fail(error,"invalid particle draw data");
    for(float v:vp.values)if(!isfinite(v))return render_fail(error,"invalid particle VP");
    Matrix4 orientation{};
    if(!view_look_at(&orientation,view.eye,view.target,view.up))return render_fail(error,"invalid particle camera");
    for(uint32_t i=0;i<count;++i){
        if(!particle_sprite_valid(sprites[i]))return render_fail(error,"invalid particle sprite");
        const auto &c=sprites[i].center;
        const double depth=-(double(orientation.values[2])*(double(c.x)-view.eye.x)+
            double(orientation.values[6])*(double(c.y)-view.eye.y)+double(orientation.values[10])*(double(c.z)-view.eye.z));
        if(!isfinite(depth))return render_fail(error,"particle depth overflow");
        p->records[i]={sprites[i],depth,i};
    }
    sort(p->records,count);
    if(!gl_begin(error))return false;
    State old{};capture(old);
    glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);glBlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);
    glUseProgram(p->program);glBindVertexArray(p->vao);glBindBuffer(GL_ARRAY_BUFFER,p->vbo);
    glBufferSubData(GL_ARRAY_BUFFER,0,GLsizeiptr(size_t(count)*sizeof(Record)),p->records);
    glBindTexture(GL_TEXTURE_2D,atlas.id);glUniform1i(p->sheet,0);
    glUniformMatrix4fv(p->vp,1,GL_FALSE,vp.values);
    glUniform3f(p->right,orientation.values[0],orientation.values[4],orientation.values[8]);
    glUniform3f(p->up,orientation.values[1],orientation.values[5],orientation.values[9]);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(count));
    const bool ok=gl_ok(error,"particle draw");restore(old);
    const bool restored=gl_ok(error,"particle restore");
    if(ok&&restored)p->submitted=count;
    return ok&&restored;
}
} // namespace veingine::renderer3d
