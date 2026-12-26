#include "world_internal.hpp"
#include "ecs_access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <float.h>

namespace veingine::physics {
namespace {
using detail::none;
using detail::fault;
using detail::read_column;
using detail::write_column;
PhysicsResult gather(PhysicsWorld &w,uint32_t *count){
    // Query every body, not an already-complete signature. A malformed
    // external mapping or missing required component must not hide a body.
    ecs::EcsQuery q{};if(ecs::ecs_query_begin(w.ecs,{&w.ids.body,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    ecs::EcsBatch b{};ecs::EcsStatus status{};*count=0;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        const auto *body=read_column<RigidBody3D>(b,w.ids.body);
        const auto *collider=read_column<Collider3D>(b,w.ids.collider);
        auto *velocity=write_column<Velocity3D>(b,w.ids.velocity);
        auto *transform=write_column<scene::Transform>(b,w.scene.local);
        const auto *parent=read_column<scene::Parent>(b,w.scene.parent);
        if(!body||!collider||!velocity||!transform||!parent)return {PhysicsStatus::invalid,b.count?b.entities[0]:ecs::EcsEntity{}};
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];
            if(*count==w.config.max_bodies)return {PhysicsStatus::capacity,e};
            if(collider[i].shape==Shape3D::compound&&!w.compounds)return {PhysicsStatus::unsupported,e};
            if(!detail::body_within(w.config,body[i],collider[i])||!detail::finite(velocity[i])||
               (body[i].motion!=Motion3D::dynamic_body&&!detail::zero(velocity[i])))return {PhysicsStatus::invalid_body,e};
            const auto &t=transform[i];
            BodyState3D state{{t.translation,t.rotation},velocity[i]};
            if(parent[i].entity.generation||t.scale.x!=1||t.scale.y!=1||t.scale.z!=1||!detail::normalize(&state.pose)||!detail::point_within(w.config,state.pose.translation))
                return {PhysicsStatus::invalid_transform,e};
            if(!detail::state_within(w.config,state))return {PhysicsStatus::invalid_body,e};
            if(w.mesh_state||mesh_shape(collider[i].shape)){
                const auto mesh=detail::gather_mesh(w,*count,e,collider[i]);if(mesh.status!=PhysicsStatus::ok)return mesh;
            }
            w.rows[(*count)++]={e,&body[i],&collider[i],&transform[i],&velocity[i],state,detail::lookup(w,e)};
        }
    }
    return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::invalid,{}};
}
void remove_slot(PhysicsWorld &w,uint32_t slot){
    w.backend.remove(w.context,slot);
    detail::slot_unlink(w,slot);
}
bool add_slot(PhysicsWorld &w,uint32_t row,detail::Row &r,bool sensor){
    const auto slot=w.free_head;if(slot==none)return false;
    if(r.collider->shape==Shape3D::compound){if(!detail::add_compound_body(w,slot,r,sensor))return false;}
    else if(mesh_shape(r.collider->shape)){if(!detail::add_mesh_body(w,row,slot,r,sensor))return false;}
    else if(!w.backend.add(w.context,slot,*r.body,*r.collider,r.state,sensor))return false;
    detail::slot_link(w,slot,r.entity);
    auto &s=w.slots[slot];s.body=*r.body;s.collider=*r.collider;s.sensor=sensor;
    s.last={{r.transform->translation,r.transform->rotation},*r.velocity};r.slot=slot;return true;
}
}
namespace {
PhysicsResult step_internal(PhysicsWorld *w){
    // All ECS input validation and capacity preflight precede backend mutation.
    const auto conflict=detail::conflicting_bodies(w->ecs,w->ids);if(conflict.status!=PhysicsStatus::ok)return conflict;
    const auto mesh_start=detail::mesh_begin(*w);if(mesh_start.status!=PhysicsStatus::ok)return mesh_start;
    uint32_t sensors{};const auto sensor_result=detail::sensor_preflight(w->ecs,w->ids.sensor,w->ids.body,bool(w->backend.capabilities&physics_sensors),&sensors);
    if(sensor_result.status!=PhysicsStatus::ok)return sensor_result;
    uint32_t count{};const auto preflight=gather(*w,&count);
    if(preflight.status!=PhysicsStatus::ok)return preflight;
    detail::CcdBatch ccd{};const auto ccd_preflight=detail::gather_ccd(*w,&ccd);if(ccd_preflight.status!=PhysicsStatus::ok)return ccd_preflight;
    const auto compound_preflight=detail::gather_compounds(*w,count);if(compound_preflight.status!=PhysicsStatus::ok)return compound_preflight;
    detail::LoadBatch loads{};
    const auto load_preflight=detail::gather_loads(*w,&loads);
    if(load_preflight.status!=PhysicsStatus::ok)return load_preflight;
    const auto constraint_preflight=detail::gather_constraints(*w);
    if(constraint_preflight.status!=PhysicsStatus::ok)return constraint_preflight;
    const auto mesh_preflight=detail::prepare_meshes(*w);if(mesh_preflight.status!=PhysicsStatus::ok)return mesh_preflight;
    for(uint32_t i=0;i<w->count;++i)w->slots[w->active[i]].seen=false;
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.slot!=none&&detail::body_matches(w->slots[r.slot],r,sensors&&ecs::ecs_has(w->ecs,r.entity,w->ids.sensor))&&(!w->mesh_state||detail::mesh_matches(*w,i,r.slot))&&
           (r.collider->shape!=Shape3D::compound||detail::compound_matches(*w,r)))w->slots[r.slot].seen=true;
        else r.slot=none; // absent or changed authored body; recreate from current ECS state
    }
    // All removed/changed joints retire before either endpoint is destroyed.
    const auto retired=detail::retire_constraints(*w);if(retired.status!=PhysicsStatus::ok)return retired;
    for(uint32_t i=0;i<w->count;){
        const auto slot=w->active[i];
        if(w->slots[slot].seen)++i;else remove_slot(*w,slot);
    }
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.slot==none){if(!add_slot(*w,i,r,sensors&&ecs::ecs_has(w->ecs,r.entity,w->ids.sensor)))return fault(*w,r.entity);}
        else {
            auto &s=w->slots[r.slot];
            // Disable removed sparse CCD during the existing live-body sync,
            // not by running a second complete body scan.
            if(s.ccd&&!ecs::ecs_has(w->ecs,s.entity,w->ids.ccd)){
                if(!w->backend.configure_ccd(w->context,r.slot,nullptr))return fault(*w,r.entity);
                s.ccd=false;
            }
            if(!detail::state_matches(s,r)&&!w->backend.write(w->context,r.slot,r.state))return fault(*w,r.entity);
        }
    }
    const auto ccd_applied=detail::apply_ccd(*w,ccd);if(ccd_applied.status!=PhysicsStatus::ok)return ccd_applied;
    const auto joints=detail::sync_constraints(*w);if(joints.status!=PhysicsStatus::ok)return joints;
    const auto applied=detail::apply_loads(*w,loads);
    if(applied.status!=PhysicsStatus::ok)return fault(*w,applied.entity);
    const float dt=float(double(w->config.fixed_step_ns)*1e-9);
    if(!w->backend.step(w->context,dt))return fault(*w);
    // Staged dynamic outputs: all validated before any native ECS write.
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.body->motion==Motion3D::dynamic_body){
            if(!w->backend.read(w->context,r.slot,&r.state)||!detail::normalize(&r.state.pose)||!detail::state_within(w->config,r.state))
                return fault(*w,r.entity);
        }
    }
    // Contact snapshot is also validated before publication. No failed
    // backend/capacity step consumes loads or exposes partial lifecycle events.
    const auto pairs=detail::capture_pairs(*w);if(pairs.status!=PhysicsStatus::ok)return pairs;
    for(uint32_t i=0;i<count;++i){
        auto &r=w->rows[i];
        if(r.body->motion==Motion3D::dynamic_body){
            r.transform->translation=r.state.pose.translation;r.transform->rotation=r.state.pose.rotation;*r.velocity=r.state.velocity;
        }
        // Static and kinematic transforms are authored ECS inputs. Dynamic
        // outputs are committed once, the backend is only a solver cache.
        w->slots[r.slot].last={{r.transform->translation,r.transform->rotation},*r.velocity};
    }
    detail::commit_compounds(*w);detail::commit_meshes(*w,count);
    w->sensors=sensors;w->ccd_bodies=ccd.count;detail::consume_loads(loads);
    return {};
}
}
PhysicsResult physics_step(PhysicsWorld *w){
    if(!w)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    w->busy=true;const auto result=step_internal(w);w->busy=false;return result;
}
namespace {
bool translation_valid(scene::Vec3 a,scene::Vec3 b){
    const double x=double(b.x)-a.x,y=double(b.y)-a.y,z=double(b.z)-a.z;
    const double length2=x*x+y*y+z*z;
    // Native ray/sweep broadphase normalizes its direction in float.
    return length2>=FLT_MIN&&length2<FLT_MAX;
}
PhysicsResult resolve_hit(PhysicsWorld &w,const BackendHit3D &hit,SensorRayMode mode,uint32_t ignored,PhysicsHit3D *out){
    if(!hit.hit){*out={};return {};}
    if(hit.slot>=w.config.max_bodies||hit.slot==ignored||!w.slots[hit.slot].entity.generation||
       !sensor_ray_matches(mode,w.slots[hit.slot].sensor)||!isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1||!detail::finite(hit.position)||!detail::finite(hit.normal))
        return fault(w);
    const auto ent=w.slots[hit.slot].entity;
    if(!ecs::ecs_alive(w.ecs,ent)||!ecs::ecs_has(w.ecs,ent,w.ids.body))return {PhysicsStatus::stale,ent};
    *out={ent,hit.fraction,hit.position,hit.normal,true,w.slots[hit.slot].sensor};return {};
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
    return resolve_hit(*w,hit,ray.sensors,none,out);
}
PhysicsResult physics_sweep(PhysicsWorld *w,const Sweep3D &query,PhysicsHit3D *out,ecs::EcsEntity ignore){
    if(!w||!out||!query.group||!sensor_ray_valid(query.sensors)||!detail::point_within(w->config,query.from)||
        !detail::point_within(w->config,query.to)||!translation_valid(query.from,query.to)||!detail::collider_within(w->config,query.shape))return {PhysicsStatus::invalid,{}};
    Pose3D orientation{query.from,query.rotation};if(!detail::normalize(&orientation))return {PhysicsStatus::invalid,{}};
    const auto status=query_status(*w,physics_sweeps,query.sensors);if(status!=PhysicsStatus::ok)return {status,{}};
    if(mesh_shape(query.shape.shape)||query.shape.shape==Shape3D::compound)return {PhysicsStatus::unsupported,{}};
    uint32_t ignored=none;
    if(ignore.generation){
        if(!ecs::ecs_alive(w->ecs,ignore)||!ecs::ecs_has(w->ecs,ignore,w->ids.body)||(ignored=detail::lookup(*w,ignore))==none)
            return {PhysicsStatus::stale,ignore};
    }else if(ignore.index)return {PhysicsStatus::invalid,ignore};
    auto normalized=query;normalized.rotation=orientation.rotation;
    BackendHit3D hit{};
    w->busy=true;const bool ok=w->backend.sweep(w->context,normalized,ignored,&hit);w->busy=false;
    if(!ok)return fault(*w);
    return resolve_hit(*w,hit,query.sensors,ignored,out);
}
uint32_t physics_capabilities(const PhysicsWorld *w){return w&&!w->faulted?w->backend.capabilities:0;}
} // namespace veingine::physics
