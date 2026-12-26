#include "world_internal.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"

namespace veingine::physics::detail {
namespace {
double squared(scene::Vec3 v){return double(v.x)*v.x+double(v.y)*v.y+double(v.z)*v.z;}
bool zero_vector(scene::Vec3 v){return v.x==0&&v.y==0&&v.z==0;}
bool empty(const Load3D &l){
    return zero_vector(l.force)&&zero_vector(l.torque)&&zero_vector(l.impulse)&&zero_vector(l.angular_impulse);
}
bool within(const Load3D &l,const PhysicsLimits3D &b){
    return load_valid(l)&&squared(l.force)<=double(b.max_force)*b.max_force&&
        squared(l.torque)<=double(b.max_torque)*b.max_torque&&
        squared(l.impulse)<=double(b.max_impulse)*b.max_impulse&&
        squared(l.angular_impulse)<=double(b.max_angular_impulse)*b.max_angular_impulse;
}
}
PhysicsResult gather_loads(PhysicsWorld &w,LoadBatch *out){
    const auto result=load_pool(w.ecs,w.ids.load,out);if(result.status!=PhysicsStatus::ok)return result;
    for(uint32_t i=0;i<out->count;++i){
        const auto e=out->entities[i];const auto &l=out->values[i];
        if(!within(l,w.config.limits))return {PhysicsStatus::invalid_load,e};
        if(empty(l))continue;
        const auto *body=static_cast<const RigidBody3D *>(ecs::ecs_get_const(w.ecs,e,w.ids.body));
        if(!body||body->motion!=Motion3D::dynamic_body)return {PhysicsStatus::invalid_load,e};
        if(!(w.backend.capabilities&physics_loads))return {PhysicsStatus::unsupported,e};
    }
    return {};
}
PhysicsResult apply_loads(PhysicsWorld &w,const LoadBatch &b){
    for(uint32_t i=0;i<b.count;++i){
        const auto &l=b.values[i];if(empty(l))continue;
        const auto e=b.entities[i];const uint32_t slot=lookup(w,e);
        if(slot==none||!w.backend.apply_load(w.context,slot,l))return {PhysicsStatus::backend_failed,e};
    }
    return {};
}
} // namespace veingine::physics::detail
