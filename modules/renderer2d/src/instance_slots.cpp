#include "instance_slots.hpp"
#include "instance_shader.hpp"
#include "draw.hpp"
#include "veingine/graphics/shader.hpp"
#include <limits.h>
#include <stdlib.h>

namespace veingine::renderer2d {
using graphics::BufferUsage;
using graphics::RenderError;
using graphics::Viewport;
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;
using graphics::detail::buffer_upload;

namespace detail {
bool sprite_slots_supported(uint32_t count,RenderError *e){
    if(!count||count>max_sprite_texture_slots)return render_fail(e,"invalid sprite texture slot count");
    if(count==1)return true;
    if(!gl_begin(e))return false;
    GLint fragment{},combined{};
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&fragment);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&combined);
    if(!gl_ok(e,"sprite slot limits"))return false;
    return (fragment>=int(count)&&combined>=int(count))||
           render_fail(e,"sprite texture slot count exceeds GL limit");
}
void sprite_slots_destroy(SpriteTextureSlots *slots){
    if(slots->vbo)glDeleteBuffers(1,&slots->vbo);
    graphics::shader_destroy(&slots->program);
    *slots={};
}
bool sprite_slots_create(SpriteInstanceBatch *b,uint32_t count,RenderError *e){
    auto &slots=b->slots;
    char vertex[sprite_vertex_capacity]{};
    sprite_vertex_source(vertex,true);
    // GLSL 3.3 sampler indices must be constant expressions. Generate
    // literal cases for the authored, hardware-checked slot budget.
    // Compute UV derivatives before nonuniform control flow.
    const size_t capacity=512+size_t(count)*96;
    char *fragment=static_cast<char *>(malloc(capacity));
    if(!fragment)return render_fail(e,"sprite slot shader allocation");
    int n=snprintf(fragment,capacity,
        "#version 330 core\nin vec2 uv;in vec4 tint;flat in uint slot;"
        "uniform sampler2D textures[%u];out vec4 fragment;"
        "void main(){vec2 dx=dFdx(uv),dy=dFdy(uv);switch(slot){",count);
    bool valid=n>0&&size_t(n)<capacity;
    size_t used=valid?size_t(n):0;
    for(uint32_t i=0;valid&&i<count;++i){
        n=snprintf(fragment+used,capacity-used,
                   "case %uu:fragment=textureGrad(textures[%u],uv,dx,dy)*tint;break;",i,i);
        valid=n>0&&size_t(n)<capacity-used;
        if(valid)used+=size_t(n);
    }
    if(valid){
        n=snprintf(fragment+used,capacity-used,"default:fragment=vec4(0);break;}}");
        valid=n>0&&size_t(n)<capacity-used;
    }
    const bool linked=valid&&graphics::shader_link_source(vertex,fragment,&slots.program,e);
    free(fragment);
    if(!linked)return valid?false:render_fail(e,"sprite slot shader source bound");
    slots.viewport_uniform=glGetUniformLocation(slots.program,"viewport");
    slots.texture_uniform=glGetUniformLocation(slots.program,"textures[0]");
    if(!gl_ok(e,"sprite slot uniforms"))return false;
    if(slots.viewport_uniform<0||slots.texture_uniform<0)
        return render_fail(e,"sprite slot shader missing uniforms");
    GLint units[max_sprite_texture_slots]{},previous{};
    for(uint32_t i=0;i<count;++i)units[i]=int(i);
    glGetIntegerv(GL_CURRENT_PROGRAM,&previous);
    glUseProgram(slots.program);
    glUniform1iv(slots.texture_uniform,GLsizei(count),units);
    glUseProgram(uint32_t(previous));
    glGenBuffers(1,&slots.vbo);
    if(!gl_ok(e,"sprite slot buffer creation"))return false;
    if(!slots.vbo)return render_fail(e,"sprite slot buffer generation failed");
    glBindVertexArray(b->vao);
    glBindBuffer(GL_ARRAY_BUFFER,slots.vbo);
    glVertexAttribIPointer(6,1,GL_UNSIGNED_BYTE,1,nullptr);
    glVertexAttribDivisor(6,1);
    // The ordinary shader never depends on the optional stream.
    glDisableVertexAttribArray(6);
    glBindBuffer(GL_ARRAY_BUFFER,b->vbo);
    if(!gl_ok(e,"sprite slot attribute"))return false;
    slots.count=count;
    return true;
}
} // namespace detail

bool sprite_instance_batch_draw_slots(SpriteInstanceBatch *b,const uint32_t *textures,uint32_t texture_count,
    const SpriteInstance *instances,const uint8_t *slots,size_t count,int w,int h,Viewport v,
    BlendMode blend,RenderError *e){
    if(!b||!b->vao||!b->vbo||!b->program||!b->slots.program||!b->slots.vbo||
       !textures||texture_count<2||texture_count>max_sprite_texture_slots||
       texture_count>b->slots.count||w<=0||h<=0||
       !detail::draw_valid(v,blend)||count>INT_MAX||count>size_t(PTRDIFF_MAX)/sizeof(SpriteInstance)||
       (count&&(!instances||!slots)))return render_fail(e,"invalid sprite slot draw");
    for(uint32_t i=0;i<texture_count;++i)if(!textures[i])return render_fail(e,"invalid sprite slot texture");
    for(size_t i=0;i<count;++i)if(slots[i]>=texture_count)return render_fail(e,"sprite slot index out of range");
    if(!gl_begin(e))return false;
    detail::draw_setup(v,blend,nullptr,b->slots.program,textures[0],b->vao,b->vbo,
                       b->slots.viewport_uniform,b->slots.texture_uniform,w,h);
    for(uint32_t i=1;i<texture_count;++i){
        glActiveTexture(GL_TEXTURE0+i);
        glBindSampler(i,0);
        glBindTexture(GL_TEXTURE_2D,textures[i]);
    }
    glActiveTexture(GL_TEXTURE0);
    bool uploaded=buffer_upload(GL_ARRAY_BUFFER,instances,count*sizeof(SpriteInstance),
                                &b->capacity,BufferUsage::stream,e);
    if(uploaded){
        glBindBuffer(GL_ARRAY_BUFFER,b->slots.vbo);
        uploaded=buffer_upload(GL_ARRAY_BUFFER,slots,count,&b->slots.capacity,BufferUsage::stream,e);
    }
    if(uploaded&&count){
        glEnableVertexAttribArray(6);
        glDrawArraysInstanced(GL_TRIANGLES,0,6,GLsizei(count));
    }
    glDisableVertexAttribArray(6);
    glBindBuffer(GL_ARRAY_BUFFER,b->vbo);
    detail::draw_finish();
    const bool clean=gl_ok(e,"sprite slot draw");
    return uploaded&&clean;
}
}
