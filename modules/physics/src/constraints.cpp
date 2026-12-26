#include "world_internal.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>

namespace veingine::physics::detail {
namespace {
struct ConstraintSlot {
    ecs::EcsEntity entity{};
    ConstraintBodies3D bodies{};
    Constraint3D parameters{};
    uint32_t slot{none};
};
struct ConstraintRow {
    ecs::EcsEntity entity{};
    const Constraint3D *parameters{};
    const ConstraintBodies3D *bodies{};
    uint32_t slot{none};
};
bool row_less(const ConstraintRow &a,const ConstraintRow &b){return entity_less(a.entity,b.entity);}
bool same_parameters(const Constraint3D &a,const Constraint3D &b){
    return a.kind==b.kind&&a.collide_connected==b.collide_connected&&same(a.anchor_a,b.anchor_a)&&same(a.anchor_b,b.anchor_b)&&
        same(a.rotation_a,b.rotation_a)&&same(a.rotation_b,b.rotation_b);
}
bool within_anchor(scene::Vec3 p,float limit){return double(p.x)*p.x+double(p.y)*p.y+double(p.z)*p.z<=double(limit)*limit;}
bool body_survives(const PhysicsWorld &w,ecs::EcsEntity entity){
    const uint32_t slot=lookup(w,entity);return slot!=none&&w.slots[slot].seen;
}
}
struct ConstraintState {
    ConstraintSlot *active{};
    ConstraintRow *rows{};
    uint32_t *free_slots{};
    uint32_t count{},row_count{},free_count{},orphaned{},pending_orphaned{};
};
bool constraint_state_create(PhysicsWorld &w){
    const uint32_t capacity=w.config.max_constraints;if(!capacity)return true;
    const uint64_t bytes=sizeof(ConstraintState)+uint64_t(capacity)*(sizeof(ConstraintSlot)+sizeof(ConstraintRow)+sizeof(uint32_t));
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<ConstraintState *>(calloc(1,sizeof(ConstraintState)));if(!s)return false;w.constraints=s;
    s->active=static_cast<ConstraintSlot *>(calloc(capacity,sizeof(ConstraintSlot)));
    s->rows=static_cast<ConstraintRow *>(calloc(capacity,sizeof(ConstraintRow)));
    s->free_slots=static_cast<uint32_t *>(calloc(capacity,sizeof(uint32_t)));
    if(!s->active||!s->rows||!s->free_slots)return false;
    for(uint32_t i=0;i<capacity;++i)s->free_slots[i]=capacity-i-1;
    s->free_count=capacity;w.bytes+=size_t(bytes);return true;
}
void constraint_state_destroy(ConstraintState *s){if(s){free(s->free_slots);free(s->rows);free(s->active);free(s);}}
void constraint_state_stats(const PhysicsWorld &w,PhysicsStats *out){
    if(w.constraints){out->constraints=w.constraints->count;out->constraint_capacity=w.config.max_constraints;out->orphaned_constraints=w.constraints->orphaned;}
}
PhysicsResult gather_constraints(PhysicsWorld &w){
    ecs::EcsQuery q{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.constraint,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    ecs::EcsBatch b{};const auto status=ecs::ecs_query_next(&q,&b);
    auto *s=w.constraints;if(s){s->row_count=0;s->pending_orphaned=0;}
    if(status==ecs::ECS_END)return {};
    if(status!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    if(!s)return {PhysicsStatus::unsupported,b.count?b.entities[0]:ecs::EcsEntity{}};
    size_t stride{};const auto *parameters=static_cast<const Constraint3D *>(ecs::ecs_batch_column_const(&b,w.ids.constraint,&stride));
    if(!parameters||stride!=sizeof(Constraint3D))return {PhysicsStatus::invalid,{}};
    const uint32_t entity_capacity=ecs::ecs_config(w.ecs).max_entities;
    for(uint32_t i=0;i<b.count;++i){
        const auto entity=b.entities[i];const auto &p=parameters[i];
        const auto *bodies=static_cast<const ConstraintBodies3D *>(ecs::ecs_get_const(w.ecs,entity,w.ids.constraint_bodies));
        if(!bodies||!bodies->a.generation||!bodies->b.generation||bodies->a==bodies->b||
           bodies->a.index>=entity_capacity||bodies->b.index>=entity_capacity||!constraint_valid(p)||
           !within_anchor(p.anchor_a,w.config.max_constraint_anchor)||!within_anchor(p.anchor_b,w.config.max_constraint_anchor))
            return {PhysicsStatus::invalid_constraint,entity};
        // Both actual body compositions were validated already by the body
        // gather. A gone body/component makes the relation inactive, never
        // rebound by index. The ECS owner retains it and may explicitly rewire.
        const auto *a=static_cast<const RigidBody3D *>(ecs::ecs_get_const(w.ecs,bodies->a,w.ids.body));
        const auto *other=static_cast<const RigidBody3D *>(ecs::ecs_get_const(w.ecs,bodies->b,w.ids.body));
        if(!a||!other){++s->pending_orphaned;continue;}
        if(a->motion!=Motion3D::dynamic_body&&other->motion!=Motion3D::dynamic_body)return {PhysicsStatus::invalid_constraint,entity};
        if(s->row_count==w.config.max_constraints)return {PhysicsStatus::constraint_capacity,entity};
        s->rows[s->row_count++]={entity,&p,bodies,none};
    }
    ecs::EcsBatch end{};if(ecs::ecs_query_next(&q,&end)!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    algorithm::heap_sort(s->rows,s->row_count,row_less);return {};
}
PhysicsResult retire_constraints(PhysicsWorld &w){
    auto *s=w.constraints;if(!s)return {};
    // Merge sorted authored sparse rows and old active slots in O(active).
    // Keep only exact matching values whose two body slots survive this tick.
    uint32_t row=0;
    for(uint32_t i=0;i<s->count;++i){
        const auto &old=s->active[i];
        while(row<s->row_count&&entity_less(s->rows[row].entity,old.entity))++row;
        if(row<s->row_count){
            auto &next=s->rows[row];
            if(next.entity==old.entity&&next.bodies->a==old.bodies.a&&next.bodies->b==old.bodies.b&&
               same_parameters(*next.parameters,old.parameters)&&body_survives(w,old.bodies.a)&&body_survives(w,old.bodies.b)){
                next.slot=old.slot;continue;
            }
        }
        if(!w.backend.remove_constraint(w.context,old.slot))return fault(w,old.entity);
        s->free_slots[s->free_count++]=old.slot;
    }
    return {};
}
PhysicsResult sync_constraints(PhysicsWorld &w){
    auto *s=w.constraints;if(!s)return {};
    for(uint32_t i=0;i<s->row_count;++i){
        auto &r=s->rows[i];
        if(r.slot==none){
            const uint32_t a=lookup(w,r.bodies->a),b=lookup(w,r.bodies->b);
            if(a==none||b==none||!s->free_count)return fault(w,r.entity);
            // Fixed frames are normalized with the same solver pose contract.
            // Parameters were validated before any native mutation.
            auto parameters=*r.parameters;
            Pose3D pa{parameters.anchor_a,parameters.rotation_a},pb{parameters.anchor_b,parameters.rotation_b};
            if(!normalize(&pa)||!normalize(&pb))return fault(w,r.entity);
            parameters.rotation_a=pa.rotation;parameters.rotation_b=pb.rotation;
            const uint32_t slot=s->free_slots[s->free_count-1];
            if(!w.backend.add_constraint(w.context,slot,a,b,parameters))return fault(w,r.entity);
            --s->free_count;r.slot=slot;
        }
        // Preserve authored (not normalized) values for exact edit detection.
        s->active[i]={r.entity,*r.bodies,*r.parameters,r.slot};
    }
    s->count=s->row_count;s->orphaned=s->pending_orphaned;return {};
}
} // namespace veingine::physics::detail
