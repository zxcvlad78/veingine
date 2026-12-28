#include "point_tiles.hpp"
#include "veingine/graphics/detail/error.hpp"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::renderer3d::detail {
using graphics::detail::render_fail;
bool point_tile_budget_valid(PointTileBudget b){
    return b.tile_pixels&&b.tile_pixels<=uint32_t(INT_MAX)&&b.max_tiles&&
           b.max_tiles<=uint32_t(INT_MAX)&&b.max_indices&&b.max_indices<=uint32_t(INT_MAX);
}
PointTileStorage *point_tile_storage_create(PointTileBudget b,size_t *allocated){
    if(!allocated||!point_tile_budget_valid(b)||*allocated>SIZE_MAX-sizeof(PointTileStorage))return nullptr;
    const size_t remaining=SIZE_MAX-*allocated-sizeof(PointTileStorage);
    if(size_t(b.max_tiles)>remaining/sizeof(PointTileRange))return nullptr;
    const size_t range_bytes=size_t(b.max_tiles)*sizeof(PointTileRange);
    if(size_t(b.max_indices)>(remaining-range_bytes)/sizeof(uint32_t))return nullptr;
    const size_t bytes=sizeof(PointTileStorage)+range_bytes+size_t(b.max_indices)*sizeof(uint32_t);
    auto *s=static_cast<PointTileStorage *>(calloc(1,bytes));
    if(!s)return nullptr;
    s->budget=b;s->ranges=reinterpret_cast<PointTileRange *>(s+1);
    s->indices=reinterpret_cast<uint32_t *>(s->ranges+b.max_tiles);*allocated+=bytes;
    return s;
}
void point_tile_storage_destroy(PointTileStorage *s){free(s);}
namespace {
struct Interval {double lo,hi;};
struct TileRect {uint32_t x0,x1,y0,y1;bool visible;};
struct Projection {
    double row[3][4]{},norm[3]{};
};
bool projection_init(Projection &p,const Matrix4 &vp){
    const unsigned indices[]{0,1,3};
    for(float v:vp.values)if(!isfinite(v))return false;
    for(unsigned i=0;i<3;++i){
        for(unsigned j=0;j<4;++j)p.row[i][j]=vp.values[4*j+indices[i]];
        const auto *r=p.row[i];p.norm[i]=sqrt(r[0]*r[0]+r[1]*r[1]+r[2]*r[2]);
    }
    return true;
}
Interval sphere_clip(const Projection &p,unsigned row,const float *source){
    const auto *r=p.row[row];const double a=r[0]*source[0],b=r[1]*source[1],c=r[2]*source[2];
    const double center=r[3]+a+b+c,extent=p.norm[row]*source[3];
    // Clip coordinates are ultimately evaluated by binary32 GLSL. Expand
    // both exact sphere support and dot-product rounding conservatively.
    const double pad=16*double(FLT_EPSILON)*(fabs(r[3])+fabs(a)+fabs(b)+fabs(c)+extent);
    return {nextafter(center-extent-pad,-INFINITY),nextafter(center+extent+pad,INFINITY)};
}
Interval ratio(Interval a,Interval w){
    const double x=a.lo/w.lo,y=a.lo/w.hi,z=a.hi/w.lo,t=a.hi/w.hi;
    return {nextafter(fmin(x,y),-INFINITY),nextafter(fmax(z,t),INFINITY)};
}
uint32_t tile_at(double ndc,int pixels,uint32_t extent,uint32_t tiles,bool upper){
    const double screen=(fmax(-1.,fmin(1.,ndc))*.5+.5)*pixels;
    const double at=floor(nextafter(screen/extent,upper?INFINITY:-INFINITY));
    if(at<=0)return 0;
    if(at>=double(tiles-1))return tiles-1;
    return uint32_t(at);
}
TileRect project(const Projection &p,const float *source,const PointTileFrame &f,uint32_t extent){
    const Interval w=sphere_clip(p,2,source);
    // Intersecting the eye plane makes division unreliable; keep all tiles.
    if(!(w.lo>0))return {0,f.columns-1,0,f.rows-1,true};
    const Interval x=ratio(sphere_clip(p,0,source),w),y=ratio(sphere_clip(p,1,source),w);
    if(x.hi<-1||x.lo>1||y.hi<-1||y.lo>1)return {};
    return {tile_at(x.lo,f.viewport[2],extent,f.columns,false),tile_at(x.hi,f.viewport[2],extent,f.columns,true),
            tile_at(y.lo,f.viewport[3],extent,f.rows,false),tile_at(y.hi,f.viewport[3],extent,f.rows,true),true};
}
}
bool point_tile_prepare(PointTileStorage *s,PointTileBudget b,const Matrix4 &vp,const int viewport[4],
                        PointLightSpan points,graphics::RenderError *e){
    if(!s)return render_fail(e,"missing point tile scratch");
    s->frame={};
    if(!viewport||!point_tile_budget_valid(s->budget)||!point_tile_budget_valid(b)||
       b.tile_pixels!=s->budget.tile_pixels||viewport[2]<=0||viewport[3]<=0||
       int64_t(viewport[0])+viewport[2]>INT_MAX||int64_t(viewport[1])+viewport[3]>INT_MAX||
       (points.count&&!points.data)||size_t(points.count)>SIZE_MAX/(point_light_floats*sizeof(float)))
        return render_fail(e,"invalid point tile viewport/budget");
    const uint32_t tile_cap=b.max_tiles<s->budget.max_tiles?b.max_tiles:s->budget.max_tiles;
    const uint32_t index_cap=b.max_indices<s->budget.max_indices?b.max_indices:s->budget.max_indices;
    PointTileFrame f{};memcpy(f.viewport,viewport,sizeof(f.viewport));
    const uint32_t extent=b.tile_pixels;
    f.columns=1+(uint32_t(viewport[2])-1)/extent;f.rows=1+(uint32_t(viewport[3])-1)/extent;
    if(uint64_t(f.columns)*f.rows>tile_cap)return render_fail(e,"point tile count exceeds capacity");
    f.tile_count=f.columns*f.rows;f.source_count=points.count;
    Projection p{};if(!projection_init(p,vp))return render_fail(e,"invalid point tile projection");
    memset(s->ranges,0,size_t(f.tile_count)*sizeof(PointTileRange));
    uint32_t fullscreen=0;
    for(uint32_t i=0;i<points.count;++i){
        const float *source=points.data+size_t(i)*point_light_floats;
        if(!isfinite(source[0])||!isfinite(source[1])||!isfinite(source[2])||!isfinite(source[3])||source[3]<=0)
            return render_fail(e,"invalid point tile sphere");
        const auto rect=project(p,source,f,extent);if(!rect.visible)continue;
        if(!rect.x0&&!rect.y0&&rect.x1==f.columns-1&&rect.y1==f.rows-1){++fullscreen;continue;}
        for(uint32_t y=rect.y0;y<=rect.y1;++y)
            for(uint32_t x=rect.x0;x<=rect.x1;++x)++s->ranges[y*f.columns+x].count;
    }
    uint32_t cursor=0;
    for(uint32_t i=0;i<f.tile_count;++i){
        auto &r=s->ranges[i];r.count+=fullscreen;
        // A tile containing every source has an implicit ascending list.
        // No repeated index payload or fetch, including the dense overlap case.
        if(points.count&&r.count==points.count){r.offset=0;continue;}
        if(r.count>index_cap-cursor)return render_fail(e,"point tile index capacity exceeded");
        r.offset=cursor;cursor+=r.count;r.count=0;
    }
    f.index_count=cursor;
    // Stable source order in every non-full tile. Entirely implicit lists
    // require neither a second projection pass nor index writes.
    if(cursor)for(uint32_t i=0;i<points.count;++i){
        const auto rect=project(p,points.data+size_t(i)*point_light_floats,f,extent);if(!rect.visible)continue;
        for(uint32_t y=rect.y0;y<=rect.y1;++y)
            for(uint32_t x=rect.x0;x<=rect.x1;++x){
                auto &r=s->ranges[y*f.columns+x];
                if(r.count!=points.count)s->indices[r.offset+r.count++]=i;
            }
    }
    s->frame=f;return true;
}
}
