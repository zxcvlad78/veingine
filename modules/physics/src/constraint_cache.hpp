#pragma once
#include "body_cache.hpp"
#include "ecs_access.hpp"
#include "pair_history.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>
namespace veingine::physics::detail {
// Shared bounded sparse authored rows / sorted generation-aware native slots.
// Parameters and validation remain in their dimensional owning code.
template<class P>struct JointSlot {
    ecs::EcsEntity entity{};ConstraintBodies bodies{};P parameters{};uint32_t slot{none};
};
template<class P>struct JointRow {
    ecs::EcsEntity entity{};const P *parameters{};const ConstraintBodies *bodies{};uint32_t slot{none};
};
template<class P>struct JointState {
    JointSlot<P> *active{};JointRow<P> *rows{};uint32_t *free_slots{};
    uint32_t count{},row_count{},free_count{},orphaned{},pending_orphaned{};
};
template<class W,class P>bool joint_state_create(W &w,JointState<P> **out){
    const uint32_t capacity=w.config.max_constraints;if(!capacity)return true;
    const uint64_t bytes=sizeof(JointState<P>)+uint64_t(capacity)*(sizeof(JointSlot<P>)+sizeof(JointRow<P>)+sizeof(uint32_t));
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<JointState<P> *>(calloc(1,sizeof(JointState<P>)));if(!s)return false;*out=s;
    s->active=static_cast<JointSlot<P> *>(calloc(capacity,sizeof(JointSlot<P>)));
    s->rows=static_cast<JointRow<P> *>(calloc(capacity,sizeof(JointRow<P>)));
    s->free_slots=static_cast<uint32_t *>(calloc(capacity,sizeof(uint32_t)));
    if(!s->active||!s->rows||!s->free_slots)return false;
    for(uint32_t i=0;i<capacity;++i)s->free_slots[i]=capacity-i-1;
    s->free_count=capacity;w.bytes+=size_t(bytes);return true;
}
template<class P>void joint_state_destroy(JointState<P> *s){if(s){free(s->free_slots);free(s->rows);free(s->active);free(s);}}
template<class W,class P,class Stats>void joint_stats(const W &w,const JointState<P> *s,Stats *out){
    if(s){out->constraints=s->count;out->constraint_capacity=w.config.max_constraints;out->orphaned_constraints=s->orphaned;}
}
template<class W,class P,class Validate>PhysicsResult gather_joints(W &w,JointState<P> *s,ecs::EcsComponent joint_id,ecs::EcsComponent other_joint,ecs::EcsComponent body_id,Validate validate){
    ecs::EcsQuery q{};if(ecs::ecs_query_begin(w.ecs,{&joint_id,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    ecs::EcsBatch b{};const auto status=ecs::ecs_query_next(&q,&b);
    if(s){s->row_count=0;s->pending_orphaned=0;}
    if(status==ecs::ECS_END)return {};
    if(status!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    if(!s)return {PhysicsStatus::unsupported,b.count?b.entities[0]:ecs::EcsEntity{}};
    const auto *parameters=read_column<P>(b,joint_id);if(!parameters)return {PhysicsStatus::invalid,{}};
    const uint32_t capacity=ecs::ecs_config(w.ecs).max_entities;
    for(uint32_t i=0;i<b.count;++i){
        const auto ent=b.entities[i];const auto &p=parameters[i];
        const auto *bodies=static_cast<const ConstraintBodies *>(ecs::ecs_get_const(w.ecs,ent,w.ids.constraint_bodies));
        if(!bodies||!bodies->a.generation||!bodies->b.generation||bodies->a==bodies->b||
            bodies->a.index>=capacity||bodies->b.index>=capacity||ecs::ecs_has(w.ecs,ent,other_joint)||!validate(w.config,p))
            return {PhysicsStatus::invalid_constraint,ent};
        // Removed body/component makes the relation inactive, never rebound by index.
        const auto *a=static_cast<const RigidBody *>(ecs::ecs_get_const(w.ecs,bodies->a,body_id));
        const auto *other=static_cast<const RigidBody *>(ecs::ecs_get_const(w.ecs,bodies->b,body_id));
        if(!a||!other){++s->pending_orphaned;continue;}
        if(a->motion!=Motion::dynamic_body&&other->motion!=Motion::dynamic_body)return {PhysicsStatus::invalid_constraint,ent};
        if(s->row_count==w.config.max_constraints)return {PhysicsStatus::constraint_capacity,ent};
        s->rows[s->row_count++]={ent,&p,bodies,none};
    }
    ecs::EcsBatch end{};if(ecs::ecs_query_next(&q,&end)!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    algorithm::heap_sort(s->rows,s->row_count,[](const JointRow<P> &a,const JointRow<P> &b){return entity_less(a.entity,b.entity);});
    return {};
}
template<class W>bool joint_body_survives(const W &w,ecs::EcsEntity entity){
    const auto slot=slot_lookup(w,entity);return slot!=none&&w.slots[slot].seen;
}
template<class W>PhysicsResult joint_fault(W &w,ecs::EcsEntity entity){w.faulted=true;return {PhysicsStatus::backend_failed,entity};}
template<class W,class P,class Same>PhysicsResult retire_joints(W &w,JointState<P> *s,Same same){
    if(!s)return {};
    // Merge sorted authored sparse rows and old active slots in O(active).
    // Only keep exact matching values whose two body slots survive this tick.
    uint32_t row=0;
    for(uint32_t i=0;i<s->count;++i){
        const auto &old=s->active[i];
        while(row<s->row_count&&entity_less(s->rows[row].entity,old.entity))++row;
        if(row<s->row_count){
            auto &next=s->rows[row];
            if(next.entity==old.entity&&next.bodies->a==old.bodies.a&&next.bodies->b==old.bodies.b&&
               same(*next.parameters,old.parameters)&&joint_body_survives(w,old.bodies.a)&&joint_body_survives(w,old.bodies.b)){
                next.slot=old.slot;continue;
            }
        }
        if(!w.backend.remove_constraint(w.context,old.slot))return joint_fault(w,old.entity);
        s->free_slots[s->free_count++]=old.slot;
    }
    return {};
}
template<class W,class P,class Prepare>PhysicsResult sync_joints(W &w,JointState<P> *s,Prepare prepare){
    if(!s)return {};
    for(uint32_t i=0;i<s->row_count;++i){
        auto &r=s->rows[i];
        if(r.slot==none){
            const auto a=slot_lookup(w,r.bodies->a),b=slot_lookup(w,r.bodies->b);
            if(a==none||b==none||!s->free_count)return joint_fault(w,r.entity);
            auto parameters=*r.parameters;if(!prepare(&parameters))return joint_fault(w,r.entity);
            const uint32_t slot=s->free_slots[s->free_count-1];
            if(!w.backend.add_constraint(w.context,slot,a,b,parameters))return joint_fault(w,r.entity);
            --s->free_count;r.slot=slot;
        }
        // Preserve authored (not normalized) values for exact edit detection.
        s->active[i]={r.entity,*r.bodies,*r.parameters,r.slot};
    }
    s->count=s->row_count;s->orphaned=s->pending_orphaned;return {};
}
} // namespace veingine::physics::detail
