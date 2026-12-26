#pragma once
#include "test_fixture.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <unistd.h>

namespace veingine::physics::test {
namespace a=veingine::assets;
struct Assets {a::AssetServer *server{};a::AssetTypeId type{};};
inline Assets assets(){
    Assets result{a::asset_server_create({nullptr,16,2,8,1,256,65536,262144,1024}),{}};
    check(result.server&&a::asset_register(result.server,a::mesh_source_loader(true),&result.type)==a::ASSET_OK,"actual typed CPU mesh source");
    return result;
}
inline void pump(Assets source){
    for(uint32_t i=0;i<5000&&a::asset_stats(source.server).pending;++i){a::asset_pump(source.server,8);usleep(1000);}
    check(!a::asset_stats(source.server).pending,"asset jobs complete");
}
inline a::AssetHandle request_mesh(Assets as,const char *key,const void *bytes,size_t size,uint64_t variant=0){
    a::AssetHandle h{};check(a::asset_request_memory(as.server,as.type,key,variant,bytes,size,&h)==a::ASSET_OK,"actual mesh request");
    pump(as);return h;
}
inline p::MeshColliderSource3D source(const char *key,a::AssetHandle handle,uint64_t variant=0){
    p::MeshColliderSource3D value{};check(strlen(key)<sizeof(value.path),"fixture path");strcpy(value.path,key);value.handle=handle;value.variant=variant;return value;
}
inline e::EcsEntity spawn_mesh(Fixture &f,const p::MeshColliderSource3D &value,p::Collider3D shape,s::Vec3 at,p::Motion3D motion=p::Motion3D::static_body){
    const auto entity=spawn(f,body(motion),shape,at);
    check(e::ecs_add(f.ecs,entity,f.ids.mesh_source,&value)==e::ECS_OK,"sparse mesh source");return entity;
}
inline p::PhysicsConfig mesh_config(Assets as,uint32_t bodies,uint32_t shapes,uint32_t triangles=0,uint32_t vertices=128){
    auto cfg=config(bodies);cfg.mesh_colliders={as.server,as.type,shapes,vertices,triangles};return cfg;
}
struct Probe {uint32_t adds{},removes{},slots[32]{},joints_added{},joints_removed{};bool fail_second{},require_joint_retired{};};
inline Probe observed;
inline bool add(void *ctx,uint32_t slot,uint32_t shape,const p::RigidBody3D &body,const p::Collider3D &c,const p::BodyState3D &state,const a::MeshData &mesh,bool sensor){
    const uint32_t i=observed.adds++;if(i<32)observed.slots[i]=shape;
    if(observed.fail_second&&i==1)return false;
    return p::bullet_backend().add_mesh(ctx,slot,shape,body,c,state,mesh,sensor);
}
inline void remove(void *ctx,uint32_t slot){if(observed.require_joint_retired)check(observed.joints_added==observed.joints_removed,"retire native joint before shape body");++observed.removes;p::bullet_backend().remove(ctx,slot);}
inline bool add_joint(void *ctx,uint32_t slot,uint32_t a,uint32_t b,const p::Constraint3D &value){
    ++observed.joints_added;return p::bullet_backend().add_constraint(ctx,slot,a,b,value);
}
inline bool remove_joint(void *ctx,uint32_t slot){++observed.joints_removed;return p::bullet_backend().remove_constraint(ctx,slot);}
inline p::Backend3D backend(){
    observed={};auto result=p::bullet_backend();result.add_mesh=add;result.remove=remove;result.add_constraint=add_joint;result.remove_constraint=remove_joint;return result;
}
} // namespace veingine::physics::test
