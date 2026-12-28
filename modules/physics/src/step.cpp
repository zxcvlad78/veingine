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
PhysicsResult gather(PhysicsWorld &w,uint32_t *count,uint32_t *mesh_rows){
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
            // The exact generational native slot only stores descriptors
            // that passed this world's immutable limits and body validation.
            // Reuse that proof and the same comparison for reconciliation;
            // any field change or new generation still receives full validation.
            auto slot=detail::lookup(w,e);
            if(slot!=none&&!detail::body_matches(w.slots[slot],body[i],collider[i]))slot=none;
            if((slot==none&&!detail::body_within(w.config,body[i],collider[i]))||!detail::finite(velocity[i])||
               (body[i].motion!=Motion3D::dynamic_body&&!detail::zero(velocity[i])))return {PhysicsStatus::invalid_body,e};
            const auto &t=transform[i];
            BodyState3D state{{t.translation,t.rotation},velocity[i]};
            if(parent[i].entity.generation||t.scale.x!=1||t.scale.y!=1||t.scale.z!=1||!detail::normalize(&state.pose)||!detail::point_within(w.config,state.pose.translation))
                return {PhysicsStatus::invalid_transform,e};
            if(!detail::state_within(w.config,state))return {PhysicsStatus::invalid_body,e};
            if(mesh_shape(collider[i].shape)){
                if(!mesh_rows)return {PhysicsStatus::unsupported,e};
                const auto mesh=detail::stage_mesh_reference(w,e,collider[i],mesh_rows+*count);
                if(mesh.status!=PhysicsStatus::ok)return mesh;
            }else if(mesh_rows)mesh_rows[*count]=none;
            w.rows[(*count)++]={e,&body[i],&collider[i],&transform[i],&velocity[i],state,slot};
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
    uint32_t *mesh_rows{};const auto mesh_start=detail::mesh_begin(*w,&mesh_rows);if(mesh_start.status!=PhysicsStatus::ok)return mesh_start;
    uint32_t sensors{};const auto sensor_result=detail::sensor_preflight(w->ecs,w->ids.sensor,w->ids.body,bool(w->backend.capabilities&physics_sensors),&sensors);
    if(sensor_result.status!=PhysicsStatus::ok)return sensor_result;
    uint32_t count{};const auto preflight=gather(*w,&count,mesh_rows);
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
        if(r.slot!=none&&w->slots[r.slot].sensor==bool(sensors&&ecs::ecs_has(w->ecs,r.entity,w->ids.sensor))&&(!mesh_shape(r.collider->shape)||detail::mesh_matches(*w,i,r.slot))&&
           (r.collider->shape!=Shape3D::compound||detail::compound_matches(*w,r)))w->slots[r.slot].seen=true;
        else {
            r.slot=none; // absent or changed authored body; recreate from current ECS state
            if(r.collider->shape==Shape3D::compound&&w->backend.prepare_compound){
                const auto prepared=detail::prepare_compound_body(*w,r);
                if(prepared.status!=PhysicsStatus::ok)return prepared;
            }
        }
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
            if(s.ccd!=detail::CcdMode::discrete){
                const auto removed=detail::disable_removed_ccd(*w,r.slot);
                if(removed.status!=PhysicsStatus::ok)return removed;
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
    w->sensors=sensors;w->ccd_bodies=ccd.count+ccd.linear.count;detail::consume_loads(loads);
    return {};
}
}
PhysicsResult physics_step(PhysicsWorld *w){
    if(!w)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    w->busy=true;
    if(w->config.job_pool){
        const auto admitted=w->backend.begin_step(w->context);
        if(admitted!=PhysicsStatus::ok){w->busy=false;return {admitted,{}};}
    }
    const auto result=step_internal(w);
    if(w->config.job_pool)w->backend.end_step(w->context);
    if(w->backend.discard_prepared_compounds)w->backend.discard_prepared_compounds(w->context);
    if(w->backend.discard_prepared_meshes)w->backend.discard_prepared_meshes(w->context);
    w->busy=false;return result;
}
} // namespace veingine::physics
