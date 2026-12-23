#include "presentation/surface/water.hpp"
#include "presentation/surface/terrain.hpp"
#include "veingine/assets/mesh.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
namespace {
struct Point {float x,z,h;};
unsigned clip_water(const Point in[3],float level,Point out[4]){
    unsigned count=0;
    for(unsigned i=0;i<3;++i){
        const auto a=in[i],b=in[(i+1)%3];
        const bool wet_a=a.h<level,wet_b=b.h<level;
        if(wet_a)out[count++]=a;
        if(wet_a!=wet_b){
            const double t=(double(level)-a.h)/(double(b.h)-a.h);
            out[count++]={float(a.x+(double(b.x)-a.x)*t),float(a.z+(double(b.z)-a.z)*t),level};
        }
    }
    return count;
}
bool positive_triangle(Point a,Point b,Point c){
    // Winding follows the same (0,0)-(1,1) diagonal as terrain.
    return (double(b.z)-a.z)*(double(c.x)-a.x)-(double(b.x)-a.x)*(double(c.z)-a.z)>0;
}
bool valid_style(const WaterSurfaceStyle &s){
    if(!isfinite(s.depth_range)||s.depth_range<=0)return false;
    for(unsigned i=0;i<3;++i)
        if(!isfinite(s.shallow[i])||s.shallow[i]<0||s.shallow[i]>1||!isfinite(s.deep[i])||s.deep[i]<0||s.deep[i]>1)return false;
    return true;
}
bool surface_vertices(const TerrainDefinition &def,const WaterSurfaceStyle &style,assets::TexturedMeshVertex *out,
                      size_t capacity,size_t *count){
    float width{},depth{};
    if(!terrain_dimensions(def.columns,def.rows,def.cell_size,nullptr,&width,&depth))return false;
    const double s=def.cell_size,left=-double(width)*.5,top=-double(depth)*.5;
    size_t written=0;
    for(uint32_t row=0;row<def.rows;++row)for(uint32_t col=0;col<def.columns;++col){
        float h[4]{};
        if(!terrain_vertex_height(def,col,row,&h[0])||!terrain_vertex_height(def,col,row+1,&h[1])||
           !terrain_vertex_height(def,col+1,row+1,&h[2])||!terrain_vertex_height(def,col+1,row,&h[3]))return false;
        const float x=float(left+col*s),z=float(top+row*s),x1=float(left+(col+1)*s),z1=float(top+(row+1)*s);
        const Point corners[]={{x,z,h[0]},{x,z1,h[1]},{x1,z1,h[2]},{x1,z,h[3]}};
        if(h[0]>=def.water_level&&h[1]>=def.water_level&&h[2]>=def.water_level&&h[3]>=def.water_level)continue;
        const unsigned triangles[][3]={{0,1,2},{0,2,3}};
        for(const auto &ids:triangles){
            Point poly[4]{},tri[]{corners[ids[0]],corners[ids[1]],corners[ids[2]]};
            const unsigned n=clip_water(tri,def.water_level,poly);
            for(unsigned k=1;k+1<n;++k){
                if(!positive_triangle(poly[0],poly[k],poly[k+1]))continue;
                if(capacity-written<3)return false;
                if(out){
                    const Point points[]{poly[0],poly[k],poly[k+1]};
                    for(unsigned v=0;v<3;++v){
                        const auto p=points[v];
                        const double t=fmin(1.,fmax(0.,(double(def.water_level)-p.h)/style.depth_range));
                        auto &vertex=out[written+v];
                        vertex={{{p.x,def.water_level,p.z},{},{0,1,0}},
                            {float((p.x-left)/width),float((p.z-top)/depth)}};
                        for(unsigned ch=0;ch<3;++ch)vertex.vertex.color[ch]=float(style.shallow[ch]+(style.deep[ch]-style.shallow[ch])*t);
                    }
                }
                written+=3;
            }
        }
    }
    *count=written;return true;
}
bool plane_hit(float height,const float origin[3],const float direction[3],double *t,float *x,float *z){
    if(!isfinite(height)||direction[1]==0)return false;
    const double time=(double(height)-origin[1])/direction[1];
    const double a=origin[0]+time*direction[0],b=origin[2]+time*direction[2];
    if(!isfinite(time)||time<0||!isfinite(a)||!isfinite(b)||fabs(a)>FLT_MAX||fabs(b)>FLT_MAX)return false;
    *t=time;*x=float(a);*z=float(b);return true;
}
}
bool water_surface_mesh(const TerrainDefinition &def,const WaterSurfaceStyle &style,size_t budget,
                        uint8_t **bytes,size_t *size){
    if(!bytes||!size||!valid_style(style))return false;
    if(!def.water_enabled){*bytes=nullptr;*size=0;return true;}
    if(!isfinite(def.water_level))return false;
    const size_t max_count=budget/sizeof(assets::TexturedMeshVertex);
    size_t count{};
    if(!surface_vertices(def,style,nullptr,max_count,&count))return false;
    if(!count){*bytes=nullptr;*size=0;return true;}
    const size_t encoded_size=assets::mesh_asset_size(count,1,0,true),vertex_bytes=count*sizeof(assets::TexturedMeshVertex);
    if(!encoded_size||encoded_size>budget||vertex_bytes>budget-encoded_size)return false;
    auto *vertices=static_cast<assets::TexturedMeshVertex *>(malloc(vertex_bytes));
    auto *encoded=static_cast<uint8_t *>(malloc(encoded_size));
    size_t written{};
    const bool ok=vertices&&encoded&&surface_vertices(def,style,vertices,count,&written)&&written==count&&
        assets::mesh_asset_encode(encoded,encoded_size,vertices,count,1,nullptr,0,true);
    free(vertices);
    if(!ok){free(encoded);return false;}
    *bytes=encoded;*size=encoded_size;return true;
}
bool world_surface_raycast(const TerrainDefinition &def,const float origin[3],const float direction[3],double *parameter){
    if(!origin||!direction||!parameter)return false;
    for(unsigned i=0;i<3;++i)if(!isfinite(origin[i])||!isfinite(direction[i]))return false;
    double best{};
    bool hit=terrain_raycast(def,origin,direction,&best);
    double t{};float x{},z{},bed{};
    if(def.water_enabled&&plane_hit(def.water_level,origin,direction,&t,&x,&z)&&(!hit||t<best)&&
       terrain_sample(def,x,z,&bed)&&bed<def.water_level){best=t;hit=true;}
    if(def.bridge_count&&!def.bridges)return false;
    for(uint32_t i=0;i<def.bridge_count;++i){
        const auto &b=def.bridges[i];
        if(!plane_hit(b.height,origin,direction,&t,&x,&z)|| (hit&&t>=best))continue;
        float x0{},z0{},x1{},z1{};
        if(!terrain_bridge_rect(def,b,&x0,&z0,&x1,&z1))return false;
        if(x>=x0&&x<x1&&z>=z0&&z<z1){best=t;hit=true;}
    }
    if(hit)*parameter=best;
    return hit;
}
}
