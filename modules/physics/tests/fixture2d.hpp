#pragma once
#include "test_fixture.hpp"
#include "veingine/physics/physics2d.hpp"
#include "veingine/physics/box2d.hpp"

namespace veingine::physics::test {
inline p::PhysicsConfig2D config2(uint32_t count){
    return {count,16666667,{0,-9.81f},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};
}
inline p::PhysicsConfig2D config2_v3(uint32_t count){
    auto c=config2(count);
    c.velocity_iterations=c.position_iterations=0;c.native_substeps=4;
    c.limits.max_angular_speed=40;
    return c;
}
inline p::Collider2D circle(float radius){return {p::Shape2D::circle,{radius,0}};}
inline p::Collider2D rectangle(p::Vec2 extents){return {p::Shape2D::box,extents};}
inline e::EcsEntity spawn2(Fixture &f,const p::RigidBody2D &b,const p::Collider2D &c,p::Vec2 at,float z=7,float angle=0,p::Velocity2D v={}){
    e::EcsEntity ent{};check(e::ecs_spawn(f.ecs,{&f.ids.body2d,1},&ent)==e::ECS_OK&&
        e::ecs_has(f.ecs,ent,f.ids.collider2d)&&e::ecs_has(f.ecs,ent,f.ids.velocity2d)&&e::ecs_has(f.ecs,ent,f.scene.parent)&&
        !e::ecs_has(f.ecs,ent,f.ids.body)&&!e::ecs_has(f.ecs,ent,f.ids.load2d),"2D required ECS composition only");
    s::Transform t{{at.x,at.y,z},{0,0,sinf(angle*.5f),cosf(angle*.5f)},{1,1,1}};
    check(e::ecs_set(f.ecs,ent,f.ids.body2d,&b)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.collider2d,&c)==e::ECS_OK&&
        e::ecs_set(f.ecs,ent,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.velocity2d,&v)==e::ECS_OK,"authored 2D body");
    return ent;
}
inline p::Velocity2D velocity2(const Fixture &f,e::EcsEntity ent){
    const auto *v=static_cast<const p::Velocity2D *>(e::ecs_get_const(f.ecs,ent,f.ids.velocity2d));check(v,"actual 2D velocity");return *v;
}
inline void steps2(p::PhysicsWorld2D *w,uint32_t n){
    for(uint32_t i=0;i<n;++i){const auto r=p::physics2d_step(w);if(r.status!=p::PhysicsStatus::ok){
        fprintf(stderr,"2D step %u: %s (%u/%u)\n",i,p::physics_status_text(r.status),r.entity.index,r.entity.generation);exit(1);}}
}
inline p::PhysicsHit2D ray2(p::PhysicsWorld2D *w,p::Vec2 a,p::Vec2 b,uint32_t group=1,uint32_t mask=1){
    p::PhysicsHit2D hit{};check(p::physics2d_raycast(w,{a,b,group,mask},&hit).status==p::PhysicsStatus::ok,"real native 2D ray");return hit;
}
} // namespace veingine::physics::test
