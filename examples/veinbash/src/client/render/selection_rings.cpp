#include "client/render/selection_rings.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace r3=renderer3d;
namespace {
// Fixed presentation-only budgets: 2.25 MiB CPU vertices and bounded clipping
// work, independent of world size and number of selected entities.
constexpr uint32_t cell_budget=65536;
constexpr double tau=6.2831853071795864769;
struct D2{double x,y;};
D2 screen_derivative(const float *m,double x,double y,double z,double dx,double dz,float width,float height){
    const double cx=m[0]*x+m[4]*y+m[8]*z+m[12],cy=m[1]*x+m[5]*y+m[9]*z+m[13],w=m[3]*x+m[7]*y+m[11]*z+m[15];
    const double dw=m[3]*dx+m[11]*dz;
    return {width*.5*((m[0]*dx+m[8]*dz)*w-cx*dw)/(w*w),
           -height*.5*((m[1]*dx+m[9]*dz)*w-cy*dw)/(w*w)};
}
}
bool selection_rings_create(SelectionRings *s,graphics::RenderError *error){
    if(!s)return false;
    s->vertices=static_cast<assets::MeshVertex *>(malloc(selection_ring_vertices*sizeof(assets::MeshVertex)));
    return s->vertices&&r3::mesh_create(&s->mesh,error);
}
void selection_rings_destroy(SelectionRings *s){if(s){r3::mesh_destroy(&s->mesh);free(s->vertices);*s={};}}
bool selection_ring_key_equal(const SelectionRingKey &a,const SelectionRingKey &b){
    if(a.terrain!=b.terrain||a.width!=b.width||a.height!=b.height||a.count!=b.count||a.count>selection_ring_requests||
       memcmp(a.vp.values,b.vp.values,sizeof(a.vp.values)))return false;
    static_assert(sizeof(SelectionRingRequest)==7*sizeof(float));
    return !memcmp(a.requests,b.requests,size_t(a.count)*sizeof(SelectionRingRequest));
}
void selection_rings_begin(SelectionRings *s){s->count=0;s->budget=cell_budget;s->pending.terrain=nullptr;s->pending.count=0;}
bool selection_rings_add(SelectionRings *s,const TerrainDefinition &terrain,const r3::Matrix4 &vp,float width,float height,
                         float x,float z,float radius,float pixel_width,const float color[3]){
    if(!s||!s->vertices||!color||!isfinite(radius)||radius<=0||!isfinite(pixel_width)||pixel_width<=0)return false;
    if(!isfinite(x)||!isfinite(z)||!isfinite(width)||!isfinite(height)||width<=0||height<=0)return false;
    if(!s->budget)return true;
    auto &key=s->pending;
    if(!key.terrain){key.terrain=&terrain;key.vp=vp;key.width=width;key.height=height;}
    else if(key.terrain!=&terrain||memcmp(key.vp.values,vp.values,sizeof(vp.values))||key.width!=width||key.height!=height)return false;
    if(key.count>=selection_ring_requests){s->budget=0;return true;}
    auto &q=key.requests[key.count++];q={x,z,radius,pixel_width,{color[0],color[1],color[2]}};
    if(key.count==selection_ring_requests)s->budget=0;
    return true;
}
namespace {
bool build_ring(SelectionRings &s,const SelectionRingKey &k,const SelectionRingRequest &q){
    const auto &terrain=*k.terrain;const auto &vp=k.vp;const float width=k.width,height=k.height,x=q.x,z=q.z,radius=q.radius,pixel_width=q.pixel_width;const auto *color=q.color;
    float center{};if(!ground_ring_height(terrain,x,z,&center))return true;
    r3::ScreenPoint3D screen{};if(!r3::project3d(&screen,vp,{x,center,z},width,height))return true;
    GroundRingWidth widths[selection_ring_samples]{};
    for(uint32_t i=0;i<selection_ring_samples;++i){
        const double a=i*tau/selection_ring_samples,dx=cos(a),dz=sin(a),px=x+radius*dx,pz=z+radius*dz;
        float y=center;ground_ring_height(terrain,float(px),float(pz),&y);
        const auto radial=screen_derivative(vp.values,px,y,pz,dx,dz,width,height),tangent=screen_derivative(vp.values,px,y,pz,-dz,dx,width,height);
        const double perpendicular=fabs(radial.x*tangent.y-radial.y*tangent.x)/hypot(tangent.x,tangent.y);
        if(!isfinite(perpendicular)||perpendicular<=0)return true;
        // Preserve the old width in logical pixels; clamp only when the inner
        // radius would collapse for a subpixel projected object.
        const double border=fmin((pixel_width+2)/(2*perpendicular),radius*.49);
        widths[i]={float(border*pixel_width/(pixel_width+2)),float(border)};
    }
    const float outline[]{.015f,.025f,.015f};
    const auto result=ground_ring_append(terrain,x,z,radius,widths,selection_ring_samples,color,outline,s.vertices,selection_ring_vertices,&s.count,&s.budget);
    if(result==GroundRingResult::limit){s.budget=0;return true;}
    return result==GroundRingResult::ok;
}
}
bool selection_rings_draw(SelectionRings *s,const r3::LitProgram &program,const r3::Matrix4 &vp,graphics::RenderError *error,bool probe){
    if(!s||!s->pending.count){if(s)s->count=0;return true;}
    if(!s->pending.terrain||memcmp(s->pending.vp.values,vp.values,sizeof(vp.values)))return false;
    if(s->cache_valid&&selection_ring_key_equal(s->pending,s->cached)){
        s->count=s->cached_vertices;
        if(s->cache_hits!=UINT64_MAX)++s->cache_hits;
    }else{
        s->cache_valid=false;s->count=0;s->budget=cell_budget;
        for(uint32_t i=0;i<s->pending.count&&s->budget;++i)if(!build_ring(*s,s->pending,s->pending.requests[i]))return false;
        if(s->builds!=UINT64_MAX)++s->builds;
        if(s->count){
            if(!r3::mesh_upload(&s->mesh,s->vertices,s->count,1,nullptr,0,graphics::BufferUsage::stream,error))return false;
            if(s->uploads!=UINT64_MAX)++s->uploads;
        }
        // Publish only the successfully built/uploaded candidate. No cache
        // change on an empty selection (the old mesh remains reusable).
        s->cached=s->pending;s->cached_vertices=s->count;s->cache_valid=true;
    }
    if(!s->count)return true;
    const r3::Material3D material{nullptr,{1,1,1,1}};
    const r3::DirectionalLightParams light{{0,1,0},{0,0,0},{1,1,1}};
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const bool depth=glIsEnabled(GL_DEPTH_TEST),offset=glIsEnabled(GL_POLYGON_OFFSET_FILL);
    GLboolean write{},colors[4]{};GLint func{};GLfloat factor{},units{};
    glGetBooleanv(GL_DEPTH_WRITEMASK,&write);glGetBooleanv(GL_COLOR_WRITEMASK,colors);glGetIntegerv(GL_DEPTH_FUNC,&func);
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR,&factor);glGetFloatv(GL_POLYGON_OFFSET_UNITS,&units);
    glEnable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDepthFunc(GL_LEQUAL);glEnable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(-1,-1);
    probe=probe&&!s->probed;s->probed|=probe;
    GLuint queries[2]{};if(probe){glGenQueries(2,queries);glBeginQuery(GL_SAMPLES_PASSED,queries[0]);}
    bool ok=r3::lit_draw(program,s->mesh,material,light,nullptr,vp.values,identity,0,false,error);
    if(probe){
        glEndQuery(GL_SAMPLES_PASSED);glDisable(GL_DEPTH_TEST);glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);
        glBeginQuery(GL_SAMPLES_PASSED,queries[1]);
        ok=r3::lit_draw(program,s->mesh,material,light,nullptr,vp.values,identity,0,false,error)&&ok;
        glEndQuery(GL_SAMPLES_PASSED);GLuint visible{},total{};glGetQueryObjectuiv(queries[0],GL_QUERY_RESULT,&visible);glGetQueryObjectuiv(queries[1],GL_QUERY_RESULT,&total);
        glDeleteQueries(2,queries);fprintf(stderr,"SELECTION_RING_DEPTH visible=%u total=%u vertices=%u\n",visible,total,s->count);
    }
    glColorMask(colors[0],colors[1],colors[2],colors[3]);glDepthMask(write);glDepthFunc(GLenum(func));glPolygonOffset(factor,units);
    if(!offset)glDisable(GL_POLYGON_OFFSET_FILL);
    if(depth)glEnable(GL_DEPTH_TEST);else glDisable(GL_DEPTH_TEST);
    return ok;
}
}
