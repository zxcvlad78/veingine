#include "world2d_internal.hpp"
#include "polygon_geometry2d.hpp"
#include "volume_query.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <float.h>
#include <string.h>
namespace veingine::physics {
namespace {
bool translation_valid(Vec2 from,Vec2 to){
    const float x=to.x-from.x,y=to.y-from.y,length2=x*x+y*y;
    // Native Box2D ray broadphase normalizes in float; its epsilon is
    // FLT_EPSILON. Reject zero/underflow and nonrepresentable directions.
    return isfinite(length2)&&length2>=FLT_EPSILON*FLT_EPSILON;
}
PhysicsStatus query_status(const PhysicsWorld2D &w,uint32_t capability,SensorRayMode mode){
    if(w.busy)return PhysicsStatus::busy;
    if(w.faulted)return PhysicsStatus::faulted;
    if(!(w.backend.capabilities&capability)||(mode!=SensorRayMode::exclude&&!(w.backend.capabilities&physics2d_sensors)))return PhysicsStatus::unsupported;
    return PhysicsStatus::ok;
}
PhysicsStatus convex_shape(const PhysicsWorld2D &w,const Collider2D &collider,const Polygon2D *polygon){
    if(!detail::collider_within2(w.config,collider))return PhysicsStatus::invalid;
    const auto shape=collider.shape;
    if(shape!=Shape2D::box&&shape!=Shape2D::circle&&shape!=Shape2D::polygon)return PhysicsStatus::unsupported;
    if(shape==Shape2D::polygon){
        const auto &l=w.config.limits;
        if(!polygon||!detail::polygon_bounds2(*polygon,l.min_extent,l.max_extent,nullptr))return PhysicsStatus::invalid;
    }else if(polygon)return PhysicsStatus::invalid;
    return PhysicsStatus::ok;
}
bool live_root(const PhysicsWorld2D &w,ecs::EcsEntity ent){
    return detail::live_volume_root(w.ecs,w.ids.body2d,ent);
}
PhysicsResult resolve_hit(PhysicsWorld2D &w,const BackendHit2D &hit,SensorRayMode mode,uint32_t group,uint32_t mask,uint32_t ignore,PhysicsHit2D *out){
    if(!hit.hit){*out={};return {};}
    if(!isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1||!detail::finite2(hit.position)||
       !detail::finite2(hit.normal)||fabs(detail::squared2(hit.normal)-1)>64*double(FLT_EPSILON))return detail::fault2(w);
    PhysicsVolumeHit2D root{};
    const auto r=detail::resolve_committed_root(w,hit.slot,mode,group,mask,ignore,&root);
    if(r.status!=PhysicsStatus::ok)return r;
    if(!live_root(w,root.entity))return {PhysicsStatus::stale,root.entity};
    *out={root.entity,hit.fraction,hit.position,hit.normal,true,root.sensor};return {};
}


}
PhysicsResult physics2d_raycast(PhysicsWorld2D *w,const Ray2D &ray,PhysicsHit2D *out){
    if(!w||!out||!sensor_ray_valid(ray.sensors)||!filter2d_valid(ray.group,ray.mask)||!detail::point_within2(w->config,ray.from)||
       !detail::point_within2(w->config,ray.to)||!translation_valid(ray.from,ray.to))return {PhysicsStatus::invalid,{}};
    const auto status=query_status(*w,physics2d_rays,ray.sensors);if(status!=PhysicsStatus::ok)return {status,{}};
    BackendHit2D hit{};w->busy=true;const bool ok=w->backend.raycast(w->context,ray,&hit);w->busy=false;
    if(!ok)return detail::fault2(*w);
    return resolve_hit(*w,hit,ray.sensors,ray.group,ray.mask,detail::none,out);
}
PhysicsResult physics2d_sweep(PhysicsWorld2D *w,const Sweep2D &query,PhysicsHit2D *out,ecs::EcsEntity ignore){
    if(!w||!out||!sensor_ray_valid(query.sensors)||!filter2d_valid(query.group,query.mask)||
       !detail::point_within2(w->config,query.from)||!detail::point_within2(w->config,query.to)||
       !translation_valid(query.from,query.to)||!isfinite(query.angle))return {PhysicsStatus::invalid,{}};
    const auto shape_status=convex_shape(*w,query.shape,query.polygon);if(shape_status!=PhysicsStatus::ok)return {shape_status,{}};
    const auto status=query_status(*w,physics2d_sweeps,query.sensors);if(status!=PhysicsStatus::ok)return {status,{}};
    uint32_t ignored{};const auto ignored_result=detail::query_ignore_slot(*w,w->ids.body2d,ignore,&ignored);if(ignored_result.status!=PhysicsStatus::ok)return ignored_result;
    BackendHit2D hit{};w->busy=true;const bool ok=w->backend.sweep(w->context,query,ignored,&hit);w->busy=false;
    if(!ok)return detail::fault2(*w);
    return resolve_hit(*w,hit,query.sensors,query.group,query.mask,ignored,out);
}
PhysicsResult physics2d_query_overlap(PhysicsWorld2D *w,const OverlapQuery2D &query,PhysicsVolumeHit2D *out,uint32_t capacity,uint32_t *count,ecs::EcsEntity ignore){
    if(!w||!detail::volume_output_valid(out,capacity,count)||!sensor_ray_valid(query.sensors)||!filter2d_valid(query.group,query.mask)||
       !detail::point_within2(w->config,query.pose.position)||!isfinite(query.pose.angle))return {PhysicsStatus::invalid,{}};
    const auto shape_status=convex_shape(*w,query.shape,query.polygon);if(shape_status!=PhysicsStatus::ok)return {shape_status,{}};
    const auto status=query_status(*w,physics2d_volume_queries,query.sensors);if(status!=PhysicsStatus::ok)return {status,{}};
    if(!w->config.max_query_hits)return {PhysicsStatus::unsupported,{}};
    uint32_t ignored{};const auto ignored_result=detail::query_ignore_slot(*w,w->ids.body2d,ignore,&ignored);if(ignored_result.status!=PhysicsStatus::ok)return ignored_result;
    const uint32_t limit=capacity<w->config.max_query_hits?capacity:w->config.max_query_hits;
    detail::VolumeCapture<PhysicsWorld2D,OverlapQuery2D> capture{w,&query,ignored,{w->query_hits,limit}};w->busy=true;
    const bool ok=w->backend.query_overlap(w->context,query,ignored,detail::capture_volume<PhysicsWorld2D,OverlapQuery2D>,&capture);w->busy=false;
    if(!ok)return detail::fault2(*w);
    return detail::volume_publish(capture.stage,w->ecs,w->ids.body2d,w->faulted,out,count);
}
} // namespace veingine::physics
