#include "polygon_geometry2d.hpp"
#include <math.h>
#include <float.h>
namespace veingine::physics {
namespace {
bool finite(Vec2 v){return isfinite(v.x)&&isfinite(v.y);}
double distance_squared(Vec2 a,Vec2 b){const double x=double(a.x)-b.x,y=double(a.y)-b.y;return x*x+y*y;}
bool strict_turn(Vec2 a,Vec2 b,Vec2 c){
    // Native float cross products must retain their strict positive sign;
    // reject degenerate area and cancellation rather than silently hull it.
    const float x=b.x-a.x,y=b.y-a.y,u=c.x-a.x,v=c.y-a.y;
    const float p=x*v,q=y*u,cross=p-q;
    const double bound=fmax(2.*FLT_EPSILON,4.*FLT_EPSILON*(double(fabsf(p))+fabsf(q)));
    return isfinite(p)&&isfinite(q)&&isfinite(cross)&&double(cross)>bound;
}
}
bool polygon2d_valid(const Polygon2D &p){
    if(p.count<3||p.count>polygon2d_vertex_limit)return false;
    for(uint32_t i=0;i<polygon2d_vertex_limit;++i){
        const auto v=p.vertices[i];
        if(!finite(v)||(i>=p.count&&(v.x!=0||v.y!=0)))return false;
    }
    // Every triple in cyclic authored order is strictly CCW, including
    // all anchors used by native convex hull traversal. This rejects
    // concavity, self-intersections, duplicate and collinear vertices.
    for(uint32_t i=0;i<p.count-2;++i)for(uint32_t j=i+1;j<p.count-1;++j)
        for(uint32_t k=j+1;k<p.count;++k){
            const auto a=p.vertices[i],b=p.vertices[j],c=p.vertices[k];
            if(!strict_turn(a,b,c)||!strict_turn(b,c,a)||!strict_turn(c,a,b))return false;
        }
    return true;
}
namespace detail {
bool polygon_same2(const Polygon2D &a,const Polygon2D &b){
    if(a.count!=b.count)return false;
    // Compare values rather than padding, including unused zero fields.
    for(uint32_t i=0;i<polygon2d_vertex_limit;++i)if(a.vertices[i].x!=b.vertices[i].x||a.vertices[i].y!=b.vertices[i].y)return false;
    return true;
}
bool polygon_local2(const Polygon2D &source,const Pose2D &local,Polygon2D *out){
    if(!out||source.count<3||source.count>polygon2d_vertex_limit||!finite(local.position)||!isfinite(local.angle))return false;
    if(local.angle==0&&local.position.x==0&&local.position.y==0){*out=source;return true;}
    const float c=cosf(local.angle),s=sinf(local.angle);
    *out={};out->count=source.count;
    for(uint32_t i=0;i<source.count;++i){
        const auto v=source.vertices[i];
        out->vertices[i]={c*v.x-s*v.y+local.position.x,s*v.x+c*v.y+local.position.y};
    }
    return true;
}
bool polygon_bounds2(const Polygon2D &p,float min_extent,float max_extent,double *radius){
    if(!polygon2d_valid(p))return false;
    const double min2=double(min_extent)*min_extent,max2=double(max_extent)*max_extent;
    double outer=0;
    for(uint32_t i=0;i<p.count;++i){
        const double squared=distance_squared(p.vertices[i],{});
        if(squared>max2)return false;
        if(squared>outer)outer=squared;
        for(uint32_t j=0;j<i;++j)if(distance_squared(p.vertices[i],p.vertices[j])<min2)return false;
    }
    if(radius)*radius=sqrt(outer);
    return true;
}
}
} // namespace veingine::physics
