#include "world_internal.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <float.h>
namespace veingine::physics {
bool linear_cast_config_valid(const LinearCastConfig3D &c){
    return c.threshold_fraction>=0&&c.threshold_fraction<=1&&
        c.max_penetration_fraction>=0&&c.max_penetration_fraction<=1&&
        (c.threshold_fraction>0||c.max_penetration_fraction==0);
}
namespace detail {
namespace {
float inner_radius(const Collider3D &c){
    switch(c.shape){
    case Shape3D::sphere:case Shape3D::capsule_y:return c.dimensions.x;
    case Shape3D::box:return fminf(c.dimensions.x,fminf(c.dimensions.y,c.dimensions.z));
    default:return 0;
    }
}
double step_distance(const PhysicsWorld &w){
    return double(w.config.limits.max_linear_speed)*double(w.config.fixed_step_ns)*1e-9;
}
bool eligible(const PhysicsWorld &w,ecs::EcsEntity ent,const Collider3D **collider){
    const auto *body=static_cast<const RigidBody3D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.body));
    *collider=static_cast<const Collider3D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.collider));
    return body&&*collider&&body->motion==Motion3D::dynamic_body&&!ecs::ecs_has(w.ecs,ent,w.ids.sensor);
}
PhysicsResult gather_swept(PhysicsWorld &w,CcdBatch *out){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.ccd,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);
    if(status==ecs::ECS_END)return {};
    if(status!=ecs::ECS_OK||!b.count)return {PhysicsStatus::invalid,{}};
    if(!(w.backend.capabilities&physics_ccd))return {PhysicsStatus::unsupported,b.entities[0]};
    const auto *values=read_column<Ccd3D>(b,w.ids.ccd);if(!values)return {PhysicsStatus::invalid,{}};
    const auto max_distance=step_distance(w);
    for(uint32_t i=0;i<b.count;++i){
        const auto ent=b.entities[i];const auto &v=values[i];
        const Collider3D *collider{};
        if(!eligible(w,ent,&collider)||ecs::ecs_has(w.ecs,ent,w.ids.ccd_linear_cast)||
           !ccd_valid(v)||v.motion_threshold>=max_distance||v.swept_radius<w.config.limits.min_extent||
           v.swept_radius<=w.config.ccd_allowed_penetration)return {PhysicsStatus::invalid_ccd,ent};
        const auto radius=inner_radius(*collider);
        if(!radius)return {PhysicsStatus::unsupported,ent};
        if(v.swept_radius>radius)return {PhysicsStatus::invalid_ccd,ent};
    }
    ecs::EcsBatch end{};if(ecs::ecs_query_next(&q,&end)!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    out->entities=b.entities;out->values=values;out->count=b.count;return {};
}
}
PhysicsResult gather_ccd(PhysicsWorld &w,CcdBatch *out){
    *out={};
    const auto swept=gather_swept(w,out);if(swept.status!=PhysicsStatus::ok)return swept;
    const auto result=required_tag_pool(w.ecs,w.ids.ccd_linear_cast,w.ids.body,
        bool(w.backend.capabilities&physics_ccd_linear_cast)&&w.config.linear_cast.threshold_fraction>0,&out->linear);
    if(result.status!=PhysicsStatus::ok)return result;
    const auto max_distance=step_distance(w);
    for(uint32_t i=0;i<out->linear.count;++i){
        const auto ent=out->linear.entities[i];const Collider3D *collider{};
        if(!eligible(w,ent,&collider)||ecs::ecs_has(w.ecs,ent,w.ids.ccd))return {PhysicsStatus::invalid_ccd,ent};
        // Initial native capability explicitly admits only the three
        // primitives, whose SDK inner radius is exactly known preflight.
        const auto radius=inner_radius(*collider);if(!radius)return {PhysicsStatus::unsupported,ent};
        const double threshold=double(radius)*w.config.linear_cast.threshold_fraction;
        const double penetration=double(radius)*w.config.linear_cast.max_penetration_fraction;
        if(threshold>=max_distance||threshold*threshold<FLT_MIN||threshold*threshold>=FLT_MAX||
           (penetration>0&&penetration<FLT_MIN))return {PhysicsStatus::invalid_ccd,ent};
    }
    return {};
}
PhysicsResult disable_removed_ccd(PhysicsWorld &w,uint32_t slot){
    auto &s=w.slots[slot];
    if(s.ccd==CcdMode::swept_sphere&&!ecs::ecs_has(w.ecs,s.entity,w.ids.ccd)){
        if(!w.backend.configure_ccd(w.context,slot,nullptr))return fault(w,s.entity);
        s.ccd=CcdMode::discrete;
    }else if(s.ccd==CcdMode::linear_cast&&!ecs::ecs_has(w.ecs,s.entity,w.ids.ccd_linear_cast)){
        if(!w.backend.configure_linear_cast(w.context,slot,false))return fault(w,s.entity);
        s.ccd=CcdMode::discrete;
    }
    return {};
}
PhysicsResult apply_ccd(PhysicsWorld &w,const CcdBatch &batch){
    for(uint32_t i=0;i<batch.count;++i){
        const auto ent=batch.entities[i];const auto slot=lookup(w,ent);
        if(slot==none||!w.backend.configure_ccd(w.context,slot,&batch.values[i]))return fault(w,ent);
        w.slots[slot].ccd=CcdMode::swept_sphere;
    }
    for(uint32_t i=0;i<batch.linear.count;++i){
        const auto ent=batch.linear.entities[i];const auto slot=lookup(w,ent);
        if(slot==none)return fault(w,ent);
        if(w.slots[slot].ccd==CcdMode::linear_cast)continue;
        if(!w.backend.configure_linear_cast(w.context,slot,true))return fault(w,ent);
        w.slots[slot].ccd=CcdMode::linear_cast;
    }
    return {};
}
} // namespace detail
} // namespace veingine::physics
