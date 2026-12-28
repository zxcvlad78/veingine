#include "world2d_internal.hpp"
#include "ecs_access.hpp"
#include "veingine/ecs/component.hpp"
namespace veingine::physics {
namespace {
using namespace detail;
PhysicsResult gather(PhysicsWorld2D &w,uint32_t *count,bool has_sensors){
    ecs::EcsQuery q{};if(ecs::ecs_query_begin(w.ecs,{&w.ids.body2d,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    ecs::EcsBatch b{};ecs::EcsStatus status{};*count=0;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        const auto *body=read_column<RigidBody2D>(b,w.ids.body2d);
        const auto *collider=read_column<Collider2D>(b,w.ids.collider2d);
        auto *velocity=write_column<Velocity2D>(b,w.ids.velocity2d);
        auto *transform=write_column<scene::Transform>(b,w.scene.local);
        const auto *parent=read_column<scene::Parent>(b,w.scene.parent);
        if(!body||!collider||!velocity||!transform||!parent)return {PhysicsStatus::invalid,b.count?b.entities[0]:ecs::EcsEntity{}};
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];if(*count==w.config.max_bodies)return {PhysicsStatus::capacity,e};
            if((collider[i].shape==Shape2D::compound&&!w.compounds)||(collider[i].shape==Shape2D::edge&&!(w.backend.capabilities&physics2d_edges)))return {PhysicsStatus::unsupported,e};
            if(collider[i].shape==Shape2D::chain){
                if(!w.chains)return {PhysicsStatus::unsupported,e};
                if(!chain_stage2(w,e)||ecs::ecs_has(w.ecs,e,w.ids.sensor2d))return {PhysicsStatus::invalid_chain,e};
            }
            if(collider[i].shape==Shape2D::polygon){
                if(!w.polygons)return {PhysicsStatus::unsupported,e};
                if(!polygon_stage2(w,e))return {PhysicsStatus::invalid_polygon,e};
            }
            if(!body_within2(w.config,body[i],collider[i])||(body[i].motion==Motion2D::static_body&&!zero2(velocity[i])))
                return {PhysicsStatus::invalid_body,e};
            BodyState2D state{};state.velocity=velocity[i];
            if(parent[i].entity.generation||!pose_from_transform(transform[i],&state.pose)||!point_within2(w.config,state.pose.position))
                return {PhysicsStatus::invalid_transform,e};
            if(!state_within2(w.config,state))return {PhysicsStatus::invalid_body,e};
            w.rows[(*count)++]={e,&body[i],&collider[i],&transform[i],&velocity[i],state,slot_lookup(w,e),has_sensors&&ecs::ecs_has(w.ecs,e,w.ids.sensor2d)};
        }
    }
    return {status==ecs::ECS_END?PhysicsStatus::ok:PhysicsStatus::invalid,{}};
}
bool same_body(const Slot2D &s,const Row2D &r){
    return same_body_properties(s.body,*r.body)&&
        s.collider.shape==r.collider->shape&&same2(s.collider.dimensions,r.collider->dimensions)&&s.sensor==r.sensor;
}
uint32_t changed_fields(const Slot2D &s,const Row2D &r){
    uint32_t flags=0;
    if(!same2(s.last_position,r.state.pose.position))flags|=physics2d_write_position;
    if(s.last_z!=r.transform->rotation.z||s.last_w!=r.transform->rotation.w)flags|=physics2d_write_rotation;
    if(!same2(s.last_velocity.linear,r.velocity->linear)||s.last_velocity.angular!=r.velocity->angular)flags|=physics2d_write_velocity;
    return flags;
}
void remember(Slot2D &s,const Row2D &r){
    s.last_position={r.transform->translation.x,r.transform->translation.y};s.last_z=r.transform->rotation.z;
    s.last_w=r.transform->rotation.w;s.last_velocity=*r.velocity;
}
using LoadBatch2D=DenseLoadBatch<Load2D>;
bool empty(const Load2D &l){return zero2(l.force)&&zero2(l.impulse)&&l.torque==0&&l.angular_impulse==0;}
PhysicsResult gather_loads(PhysicsWorld2D &w,LoadBatch2D *out){
    const auto result=load_pool(w.ecs,w.ids.load2d,out);if(result.status!=PhysicsStatus::ok)return result;
    const auto &limits=w.config.limits;
    for(uint32_t i=0;i<out->count;++i){
        const auto e=out->entities[i];const auto &l=out->values[i];
        if(!load2d_valid(l)||!within_speed2(l.force,limits.max_force)||!within_speed2(l.impulse,limits.max_impulse)||
           fabsf(l.torque)>limits.max_torque||fabsf(l.angular_impulse)>limits.max_angular_impulse)return {PhysicsStatus::invalid_load,e};
        if(empty(l))continue;
        const auto *body=static_cast<const RigidBody2D *>(ecs::ecs_get_const(w.ecs,e,w.ids.body2d));
        if(!body||body->motion!=Motion2D::dynamic_body)return {PhysicsStatus::invalid_load,e};
        if(!(w.backend.capabilities&physics2d_loads))return {PhysicsStatus::unsupported,e};
    }
    return {};
}
PhysicsResult tick(PhysicsWorld2D &w){
    const auto conflict=conflicting_bodies(w.ecs,w.ids);if(conflict.status!=PhysicsStatus::ok)return conflict;
    uint32_t sensors{};const auto sensor_result=sensor_preflight(w.ecs,w.ids.sensor2d,w.ids.body2d,bool(w.backend.capabilities&physics2d_sensors),&sensors);if(sensor_result.status!=PhysicsStatus::ok)return sensor_result;
    TagBatch ccd{};const auto ccd_result=required_tag_pool(w.ecs,w.ids.ccd2d,w.ids.body2d,bool(w.backend.capabilities&physics2d_ccd),&ccd);
    if(ccd_result.status!=PhysicsStatus::ok)return ccd_result;
    for(uint32_t i=0;i<ccd.count;++i){
        const auto ent=ccd.entities[i];const auto *body=static_cast<const RigidBody2D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.body2d));
        if(!body||body->motion!=Motion2D::dynamic_body||ecs::ecs_has(w.ecs,ent,w.ids.sensor2d))return {PhysicsStatus::invalid_ccd,ent};
    }
    const auto chains=gather_chains2(w);if(chains.status!=PhysicsStatus::ok)return chains;
    const auto polygons=gather_polygons2(w);if(polygons.status!=PhysicsStatus::ok)return polygons;
    uint32_t count{};const auto bodies=gather(w,&count,sensors!=0);if(bodies.status!=PhysicsStatus::ok)return bodies;
    const auto compounds=gather_compounds2(w,count);if(compounds.status!=PhysicsStatus::ok)return compounds;
    const auto joints=gather_constraints2(w);if(joints.status!=PhysicsStatus::ok)return joints;
    LoadBatch2D loads{};const auto load=gather_loads(w,&loads);if(load.status!=PhysicsStatus::ok)return load;
    for(uint32_t i=0;i<w.count;++i)w.slots[w.active[i]].seen=false;
    for(uint32_t i=0;i<count;++i){
        auto &r=w.rows[i];
        if(r.slot==none)continue;
        auto &old=w.slots[r.slot];
        if(same_body(old,r)&&(r.collider->shape!=Shape2D::compound||compound_matches2(w,r))&&(r.collider->shape!=Shape2D::polygon||polygon_matches2(w,r.entity))&&(r.collider->shape!=Shape2D::chain||chain_matches2(w,r.entity))){old.seen=true;continue;}
        // Recreate exact geometry, but keep the native rotation winding if
        // the owner did not author a different quaternion. A joint reference
        // angle must not jump by full turns after a fixture edit.
        if(old.last_z==r.transform->rotation.z&&old.last_w==r.transform->rotation.w){
            BodyState2D native{};
            if(!w.backend.read(w.context,r.slot,&native)||!isfinite(native.pose.angle))return fault2(w,r.entity);
            r.state.pose.angle=native.pose.angle;
        }
        r.slot=none;
    }
    const auto retired=retire_constraints2(w);if(retired.status!=PhysicsStatus::ok)return retired;
    for(uint32_t i=0;i<w.count;){
        const auto slot=w.active[i];if(w.slots[slot].seen){++i;continue;}
        if(!w.backend.remove(w.context,slot))return fault2(w,w.slots[slot].entity);
        slot_unlink(w,slot);
    }
    for(uint32_t i=0;i<count;++i){
        auto &r=w.rows[i];
        if(r.slot==none){
            const auto slot=w.free_head;
            if(slot==none)return fault2(w,r.entity);
            bool added=false;
            if(r.collider->shape==Shape2D::compound)added=add_compound_body2(w,slot,r);
            else if(r.collider->shape==Shape2D::polygon){
                const auto *polygon=polygon_stage2(w,r.entity);
                added=polygon&&w.backend.add_polygon(w.context,slot,*r.body,r.state,*polygon->source,r.sensor);
            }else if(r.collider->shape==Shape2D::chain){
                const auto *chain=chain_stage2(w,r.entity);added=chain&&w.backend.add_chain(w.context,slot,*r.body,r.state,*chain);
            }else added=w.backend.add(w.context,slot,*r.body,*r.collider,r.state,r.sensor);
            if(!added)return fault2(w,r.entity);
            slot_link(w,slot,r.entity);auto &s=w.slots[slot];s.body=*r.body;s.collider=*r.collider;s.sensor=r.sensor;remember(s,r);r.slot=slot;
        }else{
            auto &s=w.slots[r.slot];
            if(s.ccd&&!ecs::ecs_has(w.ecs,r.entity,w.ids.ccd2d)){
                if(!w.backend.configure_ccd(w.context,r.slot,false))return fault2(w,r.entity);
                s.ccd=false;
            }
            const auto flags=changed_fields(s,r);
            if(flags&&!w.backend.write(w.context,r.slot,r.state,flags))return fault2(w,r.entity);
        }
    }
    for(uint32_t i=0;i<ccd.count;++i){
        const auto ent=ccd.entities[i];const auto slot=slot_lookup(w,ent);if(slot==none)return fault2(w,ent);
        if(!w.slots[slot].ccd){
            if(!w.backend.configure_ccd(w.context,slot,true))return fault2(w,ent);
            w.slots[slot].ccd=true;
        }
    }
    const auto synced=sync_constraints2(w);if(synced.status!=PhysicsStatus::ok)return synced;
    for(uint32_t i=0;i<loads.count;++i){
        const auto &l=loads.values[i];if(empty(l))continue;
        const auto e=loads.entities[i];const auto slot=slot_lookup(w,e);
        if(slot==none||!w.backend.apply_load(w.context,slot,l))return fault2(w,e);
    }
    if(!w.backend.step(w.context,float(double(w.config.fixed_step_ns)*1e-9)))return fault2(w);
    // Stage and validate all native outputs before a single ECS publication.
    for(uint32_t i=0;i<count;++i){
        auto &r=w.rows[i];if(r.body->motion==Motion2D::static_body)continue;
        if(!w.backend.read(w.context,r.slot,&r.state)||!state_within2(w.config,r.state))return fault2(w,r.entity);
    }
    const auto pairs=capture_pairs2(w);if(pairs.status!=PhysicsStatus::ok)return pairs;
    for(uint32_t i=0;i<count;++i){
        auto &r=w.rows[i];if(r.body->motion!=Motion2D::static_body){
            r.transform->translation.x=r.state.pose.position.x;r.transform->translation.y=r.state.pose.position.y;
            // Mathematical identity is a common cheap case. Other native
            // angles are converted to planar quaternions without resetting them.
            const float half=r.state.pose.angle*.5f;
            r.transform->rotation=half==0?scene::Quaternion{0,0,0,1}:scene::Quaternion{0,0,sinf(half),cosf(half)};*r.velocity=r.state.velocity;
        }
        remember(w.slots[r.slot],r);
    }
    commit_compounds2(w);commit_polygons2(w);commit_chains2(w);w.sensors=sensors;w.ccd_bodies=ccd.count;consume_loads(loads);
    return {};
}
}
PhysicsResult physics2d_step(PhysicsWorld2D *w){
    if(!w)return {PhysicsStatus::invalid,{}};
    if(w->busy)return {PhysicsStatus::busy,{}};
    if(w->faulted)return {PhysicsStatus::faulted,{}};
    w->busy=true;
    if(w->config.job_pool){
        const auto admitted=w->backend.begin_step(w->context);
        if(admitted!=PhysicsStatus::ok){w->busy=false;return {admitted,{}};}
    }
    const auto result=tick(*w);
    if(w->config.job_pool)w->backend.end_step(w->context);
    if(result.status!=PhysicsStatus::ok){detail::discard_polygons2(*w);detail::discard_chains2(*w);}
    w->busy=false;return result;
}
} // namespace veingine::physics
