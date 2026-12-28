#include "point_tiles.hpp"
#include "veingine/graphics/detail/gl.hpp"
#include <limits.h>
#include <stdint.h>

namespace veingine::renderer3d::detail {
using graphics::detail::gl_begin;
using graphics::detail::gl_ok;
using graphics::detail::render_fail;
namespace {
// Existing material/terrain slots0..9 and skin sampler10 are reserved.
constexpr unsigned point_texture_unit=11;
constexpr unsigned point_buffers_count=3;
constexpr GLenum formats[]{GL_RGBA32F,GL_RG32UI,GL_R32UI};
}
bool point_tile_gpu_create(LitProgram *p,graphics::RenderError *e){
    if(!p||!p->id||!p->point_capacity||!point_tile_budget_valid(p->point_tiles)||
       p->point_capacity>uint32_t(INT_MAX/2))
        return render_fail(e,"invalid tiled point program");
    if(!gl_begin(e))return false;
    GLint max_texels{},fragment_units{},combined_units{},old_buffer{},old_texture{};
    glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE,&max_texels);
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&fragment_units);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&combined_units);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&old_buffer);
    glGetIntegerv(GL_TEXTURE_BINDING_BUFFER,&old_texture);
    if(!gl_ok(e,"point tile limits"))return false;
    const uint64_t texels[]{uint64_t(p->point_capacity)*2,p->point_tiles.max_tiles,p->point_tiles.max_indices};
    const uint64_t stride[]{4*sizeof(float),sizeof(PointTileRange),sizeof(uint32_t)};
    if(max_texels<=0||fragment_units<int(point_texture_unit+point_buffers_count)||
       combined_units<int(point_texture_unit+point_buffers_count))
        return render_fail(e,"tiled point texture units unsupported");
    for(unsigned i=0;i<point_buffers_count;++i)
        if(texels[i]>uint64_t(max_texels)||texels[i]>uint64_t(PTRDIFF_MAX)/stride[i])
            return render_fail(e,"tiled point buffer capacity exceeds GL limit");
    glGenBuffers(point_buffers_count,p->point_buffers);glGenTextures(point_buffers_count,p->point_textures);
    bool ok=gl_ok(e,"point tile buffer creation");
    for(unsigned i=0;i<point_buffers_count&&ok;++i){
        if(!p->point_buffers[i]||!p->point_textures[i]){ok=render_fail(e,"point tile buffer missing");break;}
        glBindBuffer(GL_ARRAY_BUFFER,p->point_buffers[i]);
        glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(texels[i]*stride[i]),nullptr,GL_STREAM_DRAW);
        ok=gl_ok(e,"point tile buffer storage");
        if(ok){glBindTexture(GL_TEXTURE_BUFFER,p->point_textures[i]);glTexBuffer(GL_TEXTURE_BUFFER,formats[i],p->point_buffers[i]);ok=gl_ok(e,"point tile texture association");}
    }
    glBindTexture(GL_TEXTURE_BUFFER,GLuint(old_texture));glBindBuffer(GL_ARRAY_BUFFER,GLuint(old_buffer));
    return gl_ok(ok?e:nullptr,"point tile state restore")&&ok;
}
void point_tile_gpu_destroy(LitProgram *p){
    if(!p||!p->point_tiles.tile_pixels)return;
    glDeleteTextures(point_buffers_count,p->point_textures);glDeleteBuffers(point_buffers_count,p->point_buffers);
}
bool point_tile_world_prepare(const LitProgram &p,PointTileStorage *s,const Matrix4 &vp,
                              PointLightSpan points,graphics::RenderError *e){
    if(!p.point_tiles.tile_pixels||!points.count)return true;
    if(!gl_begin(e))return false;
    GLint viewport[4]{};glGetIntegerv(GL_VIEWPORT,viewport);
    if(!gl_ok(e,"point tile viewport"))return false;
    return point_tile_prepare(s,p.point_tiles,vp,viewport,points,e);
}
bool point_tile_gpu_bind(const LitProgram &p,PointLightSpan points,const PointTileStorage *s,graphics::RenderError *e){
    if(!p.id||p.point_count<0||p.point_data<0||p.point_ranges<0||p.point_indices<0||
       p.point_viewport<0||p.point_grid<0||!point_tile_budget_valid(p.point_tiles))
        return render_fail(e,"invalid tiled point program");
    for(unsigned i=0;i<point_buffers_count;++i)
        if(!p.point_buffers[i]||!p.point_textures[i])return render_fail(e,"missing tiled point buffers");
    const PointTileFrame *f=s?&s->frame:nullptr;
    if(points.count&&(!f||!f->tile_count||f->source_count!=points.count||
       f->tile_count>p.point_tiles.max_tiles||f->index_count>p.point_tiles.max_indices||
       f->tile_count>s->budget.max_tiles||f->index_count>s->budget.max_indices||
       s->budget.tile_pixels!=p.point_tiles.tile_pixels))
        return render_fail(e,"nonempty tiled lighting requires prepared world tiles");
    if(!gl_begin(e))return false;
    GLint old_buffer{},old_active{};glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&old_buffer);glGetIntegerv(GL_ACTIVE_TEXTURE,&old_active);
    if(!gl_ok(e,"point tile bind state"))return false;
    if(points.count){
        const void *payloads[]{points.data,s->ranges,s->indices};
        const size_t bytes[]{size_t(points.count)*point_light_floats*sizeof(float),
                             size_t(f->tile_count)*sizeof(PointTileRange),size_t(f->index_count)*sizeof(uint32_t)};
        for(unsigned i=0;i<point_buffers_count;++i)if(bytes[i]){
            glBindBuffer(GL_ARRAY_BUFFER,p.point_buffers[i]);
            glBufferSubData(GL_ARRAY_BUFFER,0,GLsizeiptr(bytes[i]),payloads[i]);
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER,GLuint(old_buffer));
    if(!gl_ok(e,"point tile upload"))return false;
    glUseProgram(p.id);glUniform1i(p.point_count,GLint(points.count));
    glUniform1i(p.point_data,point_texture_unit);
    glUniform1i(p.point_ranges,point_texture_unit+1);
    glUniform1i(p.point_indices,point_texture_unit+2);
    for(unsigned i=0;i<point_buffers_count;++i){
        glActiveTexture(GL_TEXTURE0+point_texture_unit+i);glBindTexture(GL_TEXTURE_BUFFER,p.point_textures[i]);
    }
    glActiveTexture(GLenum(old_active));
    if(points.count){
        glUniform4iv(p.point_viewport,1,f->viewport);
        glUniform2i(p.point_grid,GLint(p.point_tiles.tile_pixels),GLint(f->columns));
    }
    return gl_ok(e,"point tile bind");
}
}
