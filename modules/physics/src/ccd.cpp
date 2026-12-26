#include "world_internal.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
namespace veingine::physics::detail {
PhysicsResult gather_ccd(PhysicsWorld &w,CcdBatch *out){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.ccd,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status==ecs::ECS_END){*out={};return {};}
    if(status!=ecs::ECS_OK||!b.count)return {PhysicsStatus::invalid,{}};
    if(!(w.backend.capabilities&physics_ccd))return {PhysicsStatus::unsupported,b.entities[0]};
    const auto *values=read_column<Ccd3D>(b,w.ids.ccd);if(!values)return {PhysicsStatus::invalid,{}};
    const auto max_distance=double(w.config.limits.max_linear_speed)*double(w.config.fixed_step_ns)*1e-9;
    for(uint32_t i=0;i<b.count;++i){
        const auto ent=b.entities[i];const auto &v=values[i];
        const auto *body=static_cast<const RigidBody3D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.body));
        const auto *collider=static_cast<const Collider3D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.collider));
        if(!body||!collider||body->motion!=Motion3D::dynamic_body||ecs::ecs_has(w.ecs,ent,w.ids.sensor)||
           !ccd_valid(v)||v.motion_threshold>=max_distance||v.swept_radius<w.config.limits.min_extent||
           v.swept_radius<=w.config.ccd_allowed_penetration)return {PhysicsStatus::invalid_ccd,ent};
        // Explicit sphere proxy must fit the authored primitive at its COM.
        float inscribed{};
        switch(collider->shape){
        case Shape3D::sphere:case Shape3D::capsule_y:inscribed=collider->dimensions.x;break;
        case Shape3D::box:inscribed=fminf(collider->dimensions.x,fminf(collider->dimensions.y,collider->dimensions.z));break;
        default:return {PhysicsStatus::unsupported,ent};
        }
        if(v.swept_radius>inscribed)return {PhysicsStatus::invalid_ccd,ent};
    }
    ecs::EcsBatch end{};if(ecs::ecs_query_next(&q,&end)!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    *out={b.entities,values,b.count};return {};
}
PhysicsResult apply_ccd(PhysicsWorld &w,const CcdBatch &batch){
    for(uint32_t i=0;i<batch.count;++i){
        const auto ent=batch.entities[i];const auto slot=lookup(w,ent);
        if(slot==none||!w.backend.configure_ccd(w.context,slot,&batch.values[i]))return fault(w,ent);
        w.slots[slot].ccd=true;
    }
    return {};
}
} // namespace veingine::physics::detail
