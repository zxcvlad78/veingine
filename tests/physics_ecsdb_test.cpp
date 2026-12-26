#include "veingine/physics/physics.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/physics/bullet.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/ecsdb/database.hpp"
#include "veingine/scene/schema.hpp"
#include <unistd.h>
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
void mesh_authoring(bool triangle){
    namespace a=veingine::assets;
    auto *w=e::ecs_create({16,16,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"mesh owning module registration");
    const d::Binding bindings[]{{&p::rigid_body_schema(),ids.body},{&p::collider_schema(),ids.collider},
        {&p::mesh_collider_source_schema(),ids.mesh_source},{&p::velocity_schema(),ids.velocity},{&s::transform_schema(),scene.local}};
    auto *db=d::database_create(w,bindings,sizeof(bindings)/sizeof(*bindings),4096);auto *draft=d::draft_create(db);
    auto *l=luaL_newstate();check(db&&draft&&l,"actual mesh authoring registry");
    const auto &schema=p::mesh_collider_source_schema();
    check(schema.properties[0].asset_kind&&!strcmp(schema.properties[0].asset_kind,a::mesh_asset_kind)&&
        !veingine::schema::schema_default_valid(schema),"portable typed CPU mesh path, no hidden default");
    char authored_lua[256]{};
    const int size=snprintf(authored_lua,sizeof(authored_lua),"return {['physics.body3d']={motion=1,group=1,mask=1},"
        "['physics.collider3d']={shape=%u,convex_margin=0},"
        "['physics.mesh_collider_source3d']={path='geometry/shape.obj',variant=7}}",
        unsigned(triangle?p::Shape3D::triangle_mesh:p::Shape3D::convex_mesh));
    check(size>0&&size<int(sizeof(authored_lua))&&luaL_dostring(l,authored_lua)==0&&d::draft_read_lua(draft,l,-1),
        "actual Lua authored mesh path, variant, shape and body");
    e::EcsEntity entity{};check(d::draft_spawn(draft,&entity)==e::ECS_OK,"authored composition spawns actual body");
    auto src=*static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(w,entity,ids.mesh_source));
    check(!src.handle.owner&&!src.handle.generation&&!strcmp(src.path,"geometry/shape.obj")&&src.variant==7,"no fabricated native handle");
    uint8_t before[1024]{},after[1024]{};size_t before_size{},after_size{};
    check(d::entity_encode(db,entity,before,sizeof(before),&before_size),"portable mesh composition encodes");
    auto *as=a::asset_server_create({nullptr,4,1,2,1,128,4096,65536,512});a::AssetTypeId type{};
    check(as&&a::asset_register(as,a::mesh_source_loader(true),&type)==a::ASSET_OK,"actual CPU asset type");
    constexpr char obj[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    constexpr char planar[]="v 0 0 0\nv 1 0 0\nv 0 0 1\nf 1 3 2\n";
    check(a::asset_request_memory(as,type,src.path,src.variant,triangle?planar:obj,triangle?sizeof(planar)-1:sizeof(obj)-1,&src.handle)==a::ASSET_OK,"resolve exact authored asset key");
    for(uint32_t i=0;i<5000&&a::asset_stats(as).pending;++i){a::asset_pump(as,2);usleep(1000);}
    check(a::asset_get(as,src.handle,type),"real mesh decoded");
    p::PhysicsConfig cfg{2,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
    cfg.mesh_colliders={as,type,1,triangle?3u:16u,triangle?1u:0u};auto *physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"mesh physics world");
    check(p::physics_step(physics).status==p::PhysicsStatus::invalid_mesh&&!p::physics_stats(physics).bodies,"unbound portable path cannot simulate");
    check(e::ecs_set(w,entity,ids.mesh_source,&src)==e::ECS_OK&&d::entity_encode(db,entity,after,sizeof(after),&after_size)&&
        after_size==before_size&&!memcmp(before,after,before_size),"native handle excluded from canonical composition");
    check(d::draft_decode(draft,after,after_size),"restore canonical authored mesh");
    e::EcsEntity restored{};check(d::draft_spawn(draft,&restored)==e::ECS_OK,"restore portable mesh body");
    const auto *empty=static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(w,restored,ids.mesh_source));
    check(empty&&!empty->handle.owner&&!strcmp(empty->path,src.path)&&empty->variant==src.variant&&e::ecs_despawn(w,restored)==e::ECS_OK,"restored path needs local resolution");
    check(p::physics_step(physics).status==p::PhysicsStatus::ok,"real authored mesh solve");
    p::PhysicsHit3D hit{};
    check(p::physics_raycast(physics,{{.2f,3,.2f},{.2f,-1,.2f},1,1},&hit).status==p::PhysicsStatus::ok&&
        hit.hit&&hit.entity==entity&&fabsf(hit.position.y-(triangle?0.f:.6f))<.03f,"Lua authored shape actual ray");
    if(triangle)check(p::physics_raycast(physics,{{.8f,3,.8f},{.8f,-1,.8f},1,1},&hit).status==p::PhysicsStatus::ok&&!hit.hit,"Lua authored planar triangle does not cover its AABB");
    p::physics_destroy(physics);check(a::asset_release(as,src.handle)==a::ASSET_OK,"release owned handle");a::asset_server_destroy(as);
    lua_close(l);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    printf("Physics ECSDB: actual Lua authored typed mesh path, canonical restore, native binding, real %s ray passed\n",triangle?"triangle":"hull");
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
    puts("Physics ECSDB: actual Lua authored joint, canonical roundtrip, explicit native endpoint binding and real Bullet solve passed");mesh_authoring(false);mesh_authoring(true);return 0;
}
