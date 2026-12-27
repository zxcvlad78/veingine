#pragma once
#include "veingine/physics/physics.hpp"
#include "veingine/physics/bullet.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/schema/registry.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::physics::test {
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
inline void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Physics: %s\n",label);exit(1);}
}
struct Fixture {
    e::EcsWorld *ecs{};
    s::SceneComponents scene{};
    p::PhysicsComponents ids{};
};
inline Fixture fixture(uint32_t entities=128){
    Fixture f{};f.ecs=e::ecs_create({entities,32,32});
    check(f.ecs&&s::scene_register(f.ecs,&f.scene)==e::ECS_OK&&p::physics_register(f.ecs,f.scene,&f.ids)==e::ECS_OK,"module registration");
    return f;
}
inline p::PhysicsConfig config(uint32_t capacity){
    // Authored test environment, all dimensional bounds explicit.
    return {capacity,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
}
inline p::RigidBody3D body(p::Motion3D motion,uint32_t group=1,uint32_t mask=1){
    return {motion,motion==p::Motion3D::dynamic_body?2.f:0.f,.7f,0,0,0,group,mask};
}
inline p::Collider3D box(s::Vec3 extents){return {p::Shape3D::box,extents,.01f};}
inline p::Collider3D sphere(float radius){return {p::Shape3D::sphere,{radius,0,0},0};}
inline e::EcsEntity spawn(Fixture &f,const p::RigidBody3D &b,const p::Collider3D &c,s::Vec3 at){
    e::EcsEntity entity{};const e::EcsComponent ids[]{f.ids.body};
    check(e::ecs_spawn(f.ecs,{ids,1},&entity)==e::ECS_OK,"body spawn with required components");
    const auto *initial=static_cast<const s::Transform *>(e::ecs_get_const(f.ecs,entity,f.scene.local));
    check(initial&&initial->scale.x==1&&initial->rotation.w==1&&e::ecs_has(f.ecs,entity,f.ids.collider)&&
        e::ecs_has(f.ecs,entity,f.ids.velocity)&&e::ecs_has(f.ecs,entity,f.scene.parent)&&e::ecs_has(f.ecs,entity,f.scene.global),"actual required transform, collider and velocity");
    s::Transform transform{};transform.translation=at;
    check(e::ecs_set(f.ecs,entity,f.ids.body,&b)==e::ECS_OK&&e::ecs_set(f.ecs,entity,f.ids.collider,&c)==e::ECS_OK&&
          e::ecs_set(f.ecs,entity,f.scene.local,&transform)==e::ECS_OK,"explicit authored body");
    return entity;
}
inline s::Transform pose(const Fixture &f,e::EcsEntity ent){
    const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(f.ecs,ent,f.scene.local));check(t,"actual ECS transform");return *t;
}
inline p::Velocity3D velocity(const Fixture &f,e::EcsEntity ent){
    const auto *v=static_cast<const p::Velocity3D *>(e::ecs_get_const(f.ecs,ent,f.ids.velocity));check(v,"actual ECS velocity");return *v;
}
inline void steps(p::PhysicsWorld *w,uint32_t n){
    for(uint32_t i=0;i<n;++i){const auto r=p::physics_step(w);if(r.status!=p::PhysicsStatus::ok){fprintf(stderr,"Step %u %s entity=%u/%u\n",i,p::physics_status_text(r.status),r.entity.index,r.entity.generation);exit(1);}}
}
inline p::PhysicsHit3D ray(p::PhysicsWorld *w,s::Vec3 a,s::Vec3 b,uint32_t group=1,uint32_t mask=1){
    p::PhysicsHit3D hit{};
    check(p::physics_raycast(w,{a,b,group,mask},&hit).status==p::PhysicsStatus::ok,"real ray query");
    return hit;
}
} // namespace veingine::physics::test
