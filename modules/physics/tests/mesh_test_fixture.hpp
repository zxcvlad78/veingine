#pragma once
#include "test_fixture.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <unistd.h>
#if defined(VEINGINE_TEST_JOLT_HULL)
#include "veingine/physics/jolt.hpp"
#endif

namespace veingine::physics::test {
namespace a=veingine::assets;
inline p::Backend3D real_mesh_backend(){
#if defined(VEINGINE_TEST_JOLT_HULL)
    return p::jolt_backend();
#else
    return p::bullet_backend();
#endif
}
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
    auto cfg=config(bodies);cfg.mesh_colliders={as.server,as.type,shapes,vertices,triangles};
    if(triangles&&(real_mesh_backend().capabilities&p::physics_triangle_front_faces))cfg.mesh_colliders.triangle_surface=p::TriangleSurface3D::front_faces;
    if(real_mesh_backend().capabilities&p::physics_solver_resources)cfg.solver_resources={128,128,1024*1024};
    return cfg;
}
struct Probe {uint32_t adds{},removes{},slots[32]{},body_slots[32]{},joints_added{},joints_removed{},prepares{},discards{};bool fail_second{},require_joint_retired{};void *native{};};
inline Probe observed;
inline void *record_create(const p::PhysicsConfig &cfg){
    observed.native=real_mesh_backend().create(cfg);return observed.native;
}
inline bool record_prepare(void *ctx,uint32_t slot,const p::Collider3D &c,const a::MeshData &mesh){
    ++observed.prepares;return real_mesh_backend().prepare_mesh(ctx,slot,c,mesh);
}
inline void record_discard(void *ctx){++observed.discards;real_mesh_backend().discard_prepared_meshes(ctx);}
inline bool add(void *ctx,uint32_t slot,uint32_t shape,const p::RigidBody3D &body,const p::Collider3D &c,const p::BodyState3D &state,const a::MeshData &mesh,bool sensor){
    const uint32_t i=observed.adds++;if(i<32){observed.slots[i]=shape;observed.body_slots[i]=slot;}
    if(observed.fail_second&&i==1)return false;
    return real_mesh_backend().add_mesh(ctx,slot,shape,body,c,state,mesh,sensor);
}
inline void remove(void *ctx,uint32_t slot){if(observed.require_joint_retired)check(observed.joints_added==observed.joints_removed,"retire native joint before shape body");++observed.removes;real_mesh_backend().remove(ctx,slot);}
inline bool add_joint(void *ctx,uint32_t slot,uint32_t a,uint32_t b,const p::Constraint3D &value){
    ++observed.joints_added;return real_mesh_backend().add_constraint(ctx,slot,a,b,value);
}
inline bool remove_joint(void *ctx,uint32_t slot){++observed.joints_removed;return real_mesh_backend().remove_constraint(ctx,slot);}
inline p::Backend3D backend(){
    observed={};auto result=real_mesh_backend();result.create=record_create;result.add_mesh=add;result.remove=remove;result.add_constraint=add_joint;result.remove_constraint=remove_joint;
    if(result.prepare_mesh){result.prepare_mesh=record_prepare;result.discard_prepared_meshes=record_discard;}return result;
}
} // namespace veingine::physics::test
