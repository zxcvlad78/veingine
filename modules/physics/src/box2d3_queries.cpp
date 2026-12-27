#include "box2d3_internal.hpp"
#include <math.h>

namespace veingine::physics::box2d3_detail {
namespace {
static_assert(polygon2d_vertex_limit==B2_MAX_POLYGON_VERTICES);
bool make_proxy(const Collider2D &shape,const Polygon2D *polygon,Pose2D pose,b2ShapeProxy *out){
    if(!collider2d_valid(shape))return false;
    const auto transform=b2Transform{native(pose.position),b2MakeRot(pose.angle)};
    if(shape.shape==Shape2D::circle){
        if(polygon)return false;
        *out=b2MakeProxy(&transform.p,1,shape.dimensions.x);
        return true;
    }
    if(shape.shape==Shape2D::box){
        if(polygon)return false;
        const auto box=b2MakeBox(shape.dimensions.x,shape.dimensions.y);
        *out=b2MakeOffsetProxy(box.vertices,box.count,box.radius,transform.p,transform.q);
    }else if(shape.shape==Shape2D::polygon){
        // The common query preflight owns strict convexity/finite bounds.
        // Keep only the native array bound here; don't validate every
        // authored vertex twice in the hot path.
        if(!polygon||polygon->count<3||polygon->count>polygon2d_vertex_limit)return false;
        b2Vec2 points[B2_MAX_POLYGON_VERTICES]{};
        for(uint32_t i=0;i<polygon->count;++i)points[i]=native(polygon->vertices[i]);
        *out=b2MakeOffsetProxy(points,int(polygon->count),0,transform.p,transform.q);
    }else return false;
    return true;
}
bool query_matches(const Context &c,SensorRayMode mode,b2ShapeId shape){
    return mode==SensorRayMode::include||(!c.sensor_count?mode==SensorRayMode::exclude:
        sensor_ray_matches(mode,b2Shape_IsSensor(shape)));
}
struct CastQuery {
    const Context *context{};
    BackendHit2D *out{};
    uint32_t ignored{UINT32_MAX};
    SensorRayMode mode{};
    bool valid{true};
};
float cast_candidate(b2ShapeId shape,b2Vec2 point,b2Vec2 normal,float fraction,void *opaque){
    auto &query=*static_cast<CastQuery *>(opaque);
    // Initial overlap has no native surface witness. Both ray and sweep
    // skip it, rather than invent a fraction-zero contact normal.
    if(fraction==0||!query_matches(*query.context,query.mode,shape))return -1;
    const auto slot=body_slot(*query.context,b2Shape_GetBody(shape));
    if(slot==UINT32_MAX){query.valid=false;return 0;}
    if(slot==query.ignored)return -1;
    auto &out=*query.out;
    if(!out.hit||fraction<out.fraction||(fraction==out.fraction&&slot<out.slot))
        out={slot,fraction,engine(point),engine(normal),true};
    return nextafterf(out.fraction,1.f);
}
struct VolumeQuery {
    const Context *context{};
    BackendVolumeVisitor2D visitor{};
    void *user{};
    uint32_t ignored{};
    SensorRayMode mode{};
    bool valid{true},stopped{};
};
bool volume_candidate(b2ShapeId shape,void *opaque){
    auto &query=*static_cast<VolumeQuery *>(opaque);
    // Native 3.1.1 stops the current tree on false but still visits the
    // remaining body-type trees. The caller's stop is global.
    if(query.stopped)return false;
    if(!query_matches(*query.context,query.mode,shape))return true;
    const auto slot=body_slot(*query.context,b2Shape_GetBody(shape));
    if(slot==UINT32_MAX){query.valid=false;query.stopped=true;return false;}
    if(slot==query.ignored)return true;
    // Exactly one native shape per supported root. Native OverlapShape has
    // already performed shape-distance with radii and native tolerance.
    query.stopped=!query.visitor(query.user,slot);
    return !query.stopped;
}
}
bool raycast(void *opaque,const Ray2D &ray,BackendHit2D *out){
    const auto &c=*static_cast<Context *>(opaque);
    if(!out||!sensor_ray_valid(ray.sensors))return false;
    *out={};if(!c.sensor_count&&ray.sensors==SensorRayMode::only)return true;
    CastQuery query{&c,out,UINT32_MAX,ray.sensors};
    b2World_CastRay(c.world,native(ray.from),{ray.to.x-ray.from.x,ray.to.y-ray.from.y},
        {ray.group,ray.mask},cast_candidate,&query);
    return query.valid;
}
bool sweep(void *opaque,const Sweep2D &s,uint32_t ignored,BackendHit2D *out){
    const auto &c=*static_cast<Context *>(opaque);
    b2ShapeProxy proxy{};
    if(!out||!sensor_ray_valid(s.sensors)||!make_proxy(s.shape,s.polygon,{s.from,s.angle},&proxy))return false;
    *out={};if(!c.sensor_count&&s.sensors==SensorRayMode::only)return true;
    CastQuery query{&c,out,ignored,s.sensors};
    b2World_CastShape(c.world,&proxy,{s.to.x-s.from.x,s.to.y-s.from.y},
        {s.group,s.mask},cast_candidate,&query);
    return query.valid;
}
bool query_overlap(void *opaque,const OverlapQuery2D &s,uint32_t ignored,BackendVolumeVisitor2D visitor,void *user){
    const auto &c=*static_cast<Context *>(opaque);
    b2ShapeProxy proxy{};
    if(!visitor||!sensor_ray_valid(s.sensors)||!make_proxy(s.shape,s.polygon,s.pose,&proxy))return false;
    if(!c.sensor_count&&s.sensors==SensorRayMode::only)return true;
    VolumeQuery query{&c,visitor,user,ignored,s.sensors};
    b2World_OverlapShape(c.world,&proxy,{s.group,s.mask},volume_candidate,&query);
    return query.valid;
}
} // namespace veingine::physics::box2d3_detail
