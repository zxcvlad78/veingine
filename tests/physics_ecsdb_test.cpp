#include "veingine/physics/physics.hpp"
#include "veingine/physics/bullet.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace d=veingine::ecsdb;
namespace {
void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Physics ECSDB: %s\n",label);exit(1);}}
e::EcsEntity body(e::EcsWorld *w,const s::SceneComponents &scene,const p::PhysicsComponents &ids,p::Motion3D motion,s::Vec3 at){
    e::EcsEntity entity{};const p::RigidBody3D rb{motion,motion==p::Motion3D::dynamic_body?2.f:0.f,.5f,0,0,0,1,1};
    const p::Collider3D shape{p::Shape3D::sphere,{.3f,0,0},0};s::Transform transform{};transform.translation=at;
    check(e::ecs_spawn(w,{&ids.body,1},&entity)==e::ECS_OK&&e::ecs_set(w,entity,ids.body,&rb)==e::ECS_OK&&
        e::ecs_set(w,entity,ids.collider,&shape)==e::ECS_OK&&e::ecs_set(w,entity,scene.local,&transform)==e::ECS_OK,"actual ECS body");return entity;
}
}
int main(){
    auto *w=e::ecs_create({16,16,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"register owning modules");
    const d::Binding binding{&p::constraint_schema(),ids.constraint};auto *db=d::database_create(w,&binding,1,4096);auto *draft=d::draft_create(db);
    lua_State *l=luaL_newstate();check(db&&draft&&l,"actual registry and LuaJIT state");
    check(luaL_dostring(l,"return {['physics.constraint3d']={kind=2,collide_connected=false,['anchor_a.x']=1,['rotation_a.w']=1,['rotation_b.w']=1}}") ==0&&
        d::draft_read_lua(draft,l,-1),"actual Lua authored fixed joint parameters through shared schema");
    uint8_t authored[256]{},wired[256]{};size_t authored_bytes=0,wired_bytes=0;
    e::EcsEntity joint{};check(d::draft_encode(draft,authored,sizeof(authored),&authored_bytes)&&d::draft_spawn(draft,&joint)==e::ECS_OK,"portable authored composition creates actual ECS joint");
    const auto *empty=static_cast<const p::ConstraintBodies3D *>(e::ecs_get_const(w,joint,ids.constraint_bodies));
    check(empty&&!empty->a.generation&&!empty->b.generation&&!e::ecs_has(w,joint,ids.body),"native relation auto-required but not fabricated by authoring");
    const auto a=body(w,scene,ids,p::Motion3D::static_body,{0,4,0}),b=body(w,scene,ids,p::Motion3D::dynamic_body,{1,4,0});
    const p::PhysicsConfig cfg{2,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100},0,0,1,8};
    auto *physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"real backend");
    check(p::physics_step(physics).status==p::PhysicsStatus::invalid_constraint&&!p::physics_stats(physics).bodies,"unresolved native relation cannot step, no partial creation");
    const p::ConstraintBodies3D relation{a,b};check(e::ecs_set(w,joint,ids.constraint_bodies,&relation)==e::ECS_OK,"owner binds local handles after authored spawn");
    check(d::entity_encode(db,joint,wired,sizeof(wired),&wired_bytes)&&wired_bytes==authored_bytes&&!memcmp(authored,wired,wired_bytes),"bound local handles never change portable bytes");
    check(d::draft_decode(draft,wired,wired_bytes),"same canonical ECSDB codec accepts portable values");
    e::EcsEntity restored{};check(d::draft_spawn(draft,&restored)==e::ECS_OK,"restore portable parameters");
    empty=static_cast<const p::ConstraintBodies3D *>(e::ecs_get_const(w,restored,ids.constraint_bodies));
    check(empty&&!empty->a.generation&&!empty->b.generation&&e::ecs_despawn(w,restored)==e::ECS_OK,"restore requires explicit relationship resolution, never local ID replay");
    for(uint32_t i=0;i<120;++i)check(p::physics_step(physics).status==p::PhysicsStatus::ok,"actual authored fixed simulation");
    const auto *pose=static_cast<const s::Transform *>(e::ecs_get_const(w,b,scene.local));
    check(pose&&fabsf(pose->translation.y-4)<.02f&&fabsf(pose->translation.x-1)<.02f&&p::physics_stats(physics).constraints==1,"Lua-authored constraint actually holds the native dynamic body");
    p::physics_destroy(physics);lua_close(l);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    puts("Physics ECSDB: actual Lua authored joint, canonical roundtrip, explicit native endpoint binding and real Bullet solve passed");return 0;
}
