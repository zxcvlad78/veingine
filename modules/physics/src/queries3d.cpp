#include "world_internal.hpp"
#include "volume_query.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <float.h>
namespace veingine::physics {
using detail::none;
using detail::fault;
namespace {
bool translation_valid(scene::Vec3 a,scene::Vec3 b){
    const double x=double(b.x)-a.x,y=double(b.y)-a.y,z=double(b.z)-a.z;
    const double length2=x*x+y*y+z*z;
    // Native ray/sweep broadphase normalizes its direction in float.
    return length2>=FLT_MIN&&length2<FLT_MAX;
}
PhysicsResult resolve_hit(PhysicsWorld &w,const BackendHit3D &hit,SensorRayMode mode,uint32_t group,uint32_t mask,uint32_t ignored,PhysicsHit3D *out){
    if(!hit.hit){*out={};return {};}
    if(!isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1||!detail::finite(hit.position)||!detail::finite(hit.normal))return fault(w);
    PhysicsVolumeHit root{};
    const auto r=detail::resolve_committed_root(w,hit.slot,mode,group,mask,ignored,&root);
    if(r.status!=PhysicsStatus::ok)return r;
    if(!detail::live_volume_root(w.ecs,w.ids.body,root.entity))return {PhysicsStatus::stale,root.entity};
    *out={root.entity,hit.fraction,hit.position,hit.normal,true,root.sensor};return {};
}
PhysicsStatus query_status(const PhysicsWorld &w,uint32_t capability,SensorRayMode mode){
    if(w.busy)return PhysicsStatus::busy;
    if(w.faulted)return PhysicsStatus::faulted;
    if(!(w.backend.capabilities&capability)||(mode!=SensorRayMode::exclude&&!(w.backend.capabilities&physics_sensors)))return PhysicsStatus::unsupported;
    return PhysicsStatus::ok;
}
}
PhysicsResult physics_raycast(PhysicsWorld *w,const Ray3D &ray,PhysicsHit3D *out){
    if(!w||!out||!ray.group||!sensor_ray_valid(ray.sensors)||!detail::point_within(w->config,ray.from)||!detail::point_within(w->config,ray.to)||!translation_valid(ray.from,ray.to))
        return {PhysicsStatus::invalid,{}};
    const auto status=query_status(*w,physics_rays,ray.sensors);if(status!=PhysicsStatus::ok)return {status,{}};
    BackendHit3D hit{};
    w->busy=true;const bool ok=w->backend.raycast(w->context,ray,&hit);w->busy=false;
    if(!ok)return fault(*w);
    return resolve_hit(*w,hit,ray.sensors,ray.group,ray.mask,none,out);
}
PhysicsResult physics_sweep(PhysicsWorld *w,const Sweep3D &query,PhysicsHit3D *out,ecs::EcsEntity ignore){
    if(!w||!out||!query.group||!sensor_ray_valid(query.sensors)||!detail::point_within(w->config,query.from)||
        !detail::point_within(w->config,query.to)||!translation_valid(query.from,query.to)||!detail::collider_within(w->config,query.shape))return {PhysicsStatus::invalid,{}};
    Pose3D orientation{query.from,query.rotation};if(!detail::normalize(&orientation))return {PhysicsStatus::invalid,{}};
    const auto status=query_status(*w,physics_sweeps,query.sensors);if(status!=PhysicsStatus::ok)return {status,{}};
    if(mesh_shape(query.shape.shape)||query.shape.shape==Shape3D::compound)return {PhysicsStatus::unsupported,{}};
    uint32_t ignored{};const auto ignored_result=detail::query_ignore_slot(*w,w->ids.body,ignore,&ignored);
    if(ignored_result.status!=PhysicsStatus::ok)return ignored_result;
    auto normalized=query;normalized.rotation=orientation.rotation;
    BackendHit3D hit{};
    w->busy=true;const bool ok=w->backend.sweep(w->context,normalized,ignored,&hit);w->busy=false;
    if(!ok)return fault(*w);
    return resolve_hit(*w,hit,query.sensors,query.group,query.mask,ignored,out);
}
PhysicsResult physics_query_overlap(PhysicsWorld *w,const OverlapQuery3D &query,PhysicsVolumeHit3D *out,uint32_t capacity,uint32_t *count,ecs::EcsEntity ignore){
    if(!w||!detail::volume_output_valid(out,capacity,count)||!query.group||!sensor_ray_valid(query.sensors)||
       !detail::point_within(w->config,query.pose.translation)||!detail::collider_within(w->config,query.shape))return {PhysicsStatus::invalid,{}};
    auto normalized=query;if(!detail::normalize(&normalized.pose))return {PhysicsStatus::invalid,{}};
    const auto status=query_status(*w,physics_volume_queries,query.sensors);if(status!=PhysicsStatus::ok)return {status,{}};
    if(mesh_shape(query.shape.shape)||query.shape.shape==Shape3D::compound||!w->config.max_query_hits)return {PhysicsStatus::unsupported,{}};
    uint32_t ignored{};const auto ignored_result=detail::query_ignore_slot(*w,w->ids.body,ignore,&ignored);
    if(ignored_result.status!=PhysicsStatus::ok)return ignored_result;
    const auto limit=capacity<w->config.max_query_hits?capacity:w->config.max_query_hits;
    detail::VolumeCapture<PhysicsWorld,OverlapQuery3D> capture{w,&normalized,ignored,{w->query_hits,limit}};
    w->busy=true;const bool ok=w->backend.query_overlap(w->context,normalized,ignored,detail::capture_volume<PhysicsWorld,OverlapQuery3D>,&capture);w->busy=false;
    if(!ok)return fault(*w);
    return detail::volume_publish(capture.stage,w->ecs,w->ids.body,w->faulted,out,count);
}
uint32_t physics_capabilities(const PhysicsWorld *w){return w&&!w->faulted?w->backend.capabilities:0;}
} // namespace veingine::physics
