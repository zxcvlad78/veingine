#include "test_fixture.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/server.hpp"
#include <unistd.h>
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
struct Assets {a::AssetServer *server{};a::AssetTypeId type{};};
Assets assets(){
    Assets result{a::asset_server_create({nullptr,16,2,8,1,256,65536,262144,1024}),{}};
    check(result.server&&a::asset_register(result.server,a::mesh_source_loader(true),&result.type)==a::ASSET_OK,"actual typed CPU mesh source");
    return result;
}
void pump(Assets source){
    for(uint32_t i=0;i<5000&&a::asset_stats(source.server).pending;++i){a::asset_pump(source.server,8);usleep(1000);}
    check(!a::asset_stats(source.server).pending,"asset jobs complete");
}
// Actual tetrahedron is deliberately not its AABB: the slanted face
// x+y+z=1 excludes a ray well inside its bounding box.
constexpr char tetra[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
constexpr char wider[]="v 0 0 0\nv 2 0 0\nv 0 2 0\nv 0 0 2\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
constexpr char planar[]="v 0 0 0\nv 1 0 1\nv 0 1 1\nv 1 1 2\nf 1 2 3\nf 2 4 3\n";
a::AssetHandle request(Assets as,const char *key,const char *obj=tetra,uint64_t variant=0){
    a::AssetHandle h{};check(a::asset_request_memory(as.server,as.type,key,variant,obj,strlen(obj),&h)==a::ASSET_OK,"actual mesh request");
    pump(as);return h;
}
p::MeshColliderSource3D source(const char *key,a::AssetHandle handle,uint64_t variant=0){
    p::MeshColliderSource3D value{};check(strlen(key)<sizeof(value.path),"fixture path");strcpy(value.path,key);value.handle=handle;value.variant=variant;return value;
}
p::Collider3D hull(float margin=0){return {p::Shape3D::convex_mesh,{},margin};}
e::EcsEntity spawn_hull(Fixture &f,const p::MeshColliderSource3D &value,s::Vec3 at,p::Motion3D motion=p::Motion3D::static_body,float margin=0){
    const auto entity=spawn(f,body(motion),hull(margin),at);
    check(e::ecs_add(f.ecs,entity,f.ids.mesh_source,&value)==e::ECS_OK,"sparse mesh source");return entity;
}
p::PhysicsConfig hull_config(Assets as,uint32_t bodies,uint32_t shapes){
    auto cfg=config(bodies);cfg.mesh_colliders={as.server,as.type,shapes,128};return cfg;
}
struct Probe {uint32_t adds{},removes{},slots[32]{},joints_added{},joints_removed{};bool fail_second{},require_joint_retired{};};
Probe observed;
bool add(void *ctx,uint32_t slot,uint32_t shape,const p::RigidBody3D &body,const p::Collider3D &c,const p::BodyState3D &state,const a::MeshData &mesh){
    const uint32_t i=observed.adds++;if(i<32)observed.slots[i]=shape;
    if(observed.fail_second&&i==1)return false;
    return p::bullet_backend().add_convex_mesh(ctx,slot,shape,body,c,state,mesh);
}
void remove(void *ctx,uint32_t slot){if(observed.require_joint_retired)check(observed.joints_added==observed.joints_removed,"retire native joint before shape body");++observed.removes;p::bullet_backend().remove(ctx,slot);}
bool add_joint(void *ctx,uint32_t slot,uint32_t a,uint32_t b,const p::Constraint3D &value){
    ++observed.joints_added;return p::bullet_backend().add_constraint(ctx,slot,a,b,value);
}
bool remove_joint(void *ctx,uint32_t slot){++observed.joints_removed;return p::bullet_backend().remove_constraint(ctx,slot);}
p::Backend3D backend(){
    observed={};auto result=p::bullet_backend();result.add_convex_mesh=add;result.remove=remove;result.add_constraint=add_joint;result.remove_constraint=remove_joint;return result;
}
void source_and_revision(){
    auto f=fixture();const auto as=assets();const auto h=request(as,"tetra.obj",tetra,7);
    check(a::asset_matches_key(as.server,h,as.type,"tetra.obj",sizeof("tetra.obj")-1,7)&&!a::asset_matches_key(as.server,h,as.type,"tetra.obj",sizeof("tetra.obj")-1,0)&&
          !a::asset_matches_key(as.server,h,as.type,"Tetra.obj",sizeof("Tetra.obj")-1,7),"exact typed path and variant");
    auto src=source("tetra.obj",h,7);
    const auto first=spawn_hull(f,src,{0,0,0}),second=spawn_hull(f,src,{4,0,0});
    auto cfg=hull_config(as,4,1);cfg.gravity={};auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"shared hull world");
    steps(w,1);check(observed.adds==2&&observed.slots[0]==observed.slots[1]&&p::physics_stats(w).convex_shapes==1,"two native bodies share one actual shape slot");
    const auto hit=ray(w,{.2f,3,.2f},{.2f,-1,.2f});
    check(hit.hit&&hit.entity==first&&fabsf(hit.position.y-.6f)<.03f,"actual tetrahedron slope ray");
    check(!ray(w,{.8f,3,.8f},{.8f,-1,.8f}).hit,"inside AABB but outside convex hull misses");
    check(ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).entity==second,"same shared geometry translated");
    steps(w,3);check(observed.adds==2&&observed.removes==0,"unchanged shape does not rebuild");
    check(e::ecs_despawn(f.ecs,first)==e::ECS_OK,"release first body");steps(w,1);
    check(observed.removes==1&&ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).entity==second,"other body retains native shared shape");
    // A changed margin is a distinct asset-derived shape; same cap can be
    // reused after retiring the previous one.
    const auto with_margin=hull(.03f);check(e::ecs_set(f.ecs,second,f.ids.collider,&with_margin)==e::ECS_OK,"explicit hull margin");
    steps(w,1);check(observed.adds==3&&observed.removes==2,"margin rebuild");
    check(a::asset_reload_memory(as.server,h,wider,sizeof(wider)-1)==a::ASSET_OK,"actual pending asset reload");
    steps(w,1);check(observed.adds==3,"pending reload retains old published geometry");
    pump(as);steps(w,1);
    const auto reload_hit=ray(w,{4.8f,3,.8f},{4.8f,-1,.8f});
    check(reload_hit.hit&&reload_hit.entity==second&&fabsf(reload_hit.position.y-.4f)<.12f&&observed.adds==4&&observed.removes==3,
          "actual revision changes geometry without additional body");
    check(a::asset_reload_memory(as.server,h,"broken",6)==a::ASSET_OK,"failed asset reload");pump(as);steps(w,1);
    check(observed.adds==4,"failed asset reload preserves revision");
    check(a::asset_reload_memory(as.server,h,planar,sizeof(planar)-1)==a::ASSET_OK,"valid render mesh but invalid convex volume");pump(as);
    const auto invalid=p::physics_step(w);check(invalid.status==p::PhysicsStatus::invalid_mesh&&invalid.entity==second&&observed.removes==3&&
        ray(w,{4.8f,3,.8f},{4.8f,-1,.8f}).hit,"degenerate published geometry rejected before backend changes");
    check(a::asset_reload_memory(as.server,h,tetra,sizeof(tetra)-1)==a::ASSET_OK,"restore valid mesh");pump(as);steps(w,1);
    check(observed.adds==5&&observed.removes==4,"new exact valid revision restored");
    check(a::asset_release(as.server,h)==a::ASSET_OK,"caller drops final asset reference");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!p::physics_stats(w).faulted&&ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).hit,
        "stale source rejected; copied backend geometry safe");
    const auto new_h=request(as,"tetra.obj",wider,7);
    check(new_h.slot==h.slot&&new_h.generation!=h.generation&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh,"reused asset slot never silently rebinds");
    src.handle=new_h;check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&src)==e::ECS_OK,"explicit generation rebind");steps(w,1);
    check(observed.adds==6&&observed.removes==5,"actual replacement after rebind");
    check(e::ecs_despawn(f.ecs,second)==e::ECS_OK,"remove last sharing body");steps(w,1);
    check(p::physics_stats(w).convex_shapes==0&&!ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).hit,"last native body removed");
    printf("Hull real ray slope=%.5f reload=%.5f; shared shape and revision lifecycle passed\n",hit.position.y,reload_hit.position.y);
    p::physics_destroy(w);check(a::asset_release(as.server,new_h)==a::ASSET_OK&&!a::asset_stats(as.server).payload_bytes,"all source asset bytes released");
    a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void attached_reload(){
    auto f=fixture();const auto as=assets();const auto h=request(as,"joint.obj");
    const auto base=spawn_hull(f,source("joint.obj",h),{0,4,0});
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{2,4,0});
    p::Constraint3D params{};params.kind=p::ConstraintKind3D::fixed;params.anchor_a={2,0,0};
    const p::ConstraintBodies3D endpoints{base,ball};e::EcsEntity joint{};
    check(e::ecs_spawn(f.ecs,{&f.ids.constraint,1},&joint)==e::ECS_OK&&
          e::ecs_set(f.ecs,joint,f.ids.constraint,&params)==e::ECS_OK&&e::ecs_set(f.ecs,joint,f.ids.constraint_bodies,&endpoints)==e::ECS_OK,"real joint endpoints");
    auto cfg=hull_config(as,2,1);cfg.max_constraints=1;cfg.max_constraint_anchor=4;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"joint hull world");observed.require_joint_retired=true;
    steps(w,120);check(observed.adds==1&&observed.joints_added==1&&fabsf(pose(f,ball).translation.y-4)<.02f,"real fixed joint on hull body");
    check(a::asset_reload_memory(as.server,h,wider,sizeof(wider)-1)==a::ASSET_OK,"reload actual joint endpoint mesh");pump(as);steps(w,120);
    check(observed.adds==2&&observed.removes==1&&observed.joints_added==2&&observed.joints_removed==1&&
        fabsf(pose(f,ball).translation.y-4)<.02f&&p::physics_stats(w).constraints==1,"native joint survives real shape replacement");
    check(e::ecs_despawn(f.ecs,base)==e::ECS_OK,"destroy actual hull endpoint");steps(w,1);
    check(observed.joints_removed==2&&observed.removes==2&&velocity(f,ball).linear.y<-.1f,"joint retired and dynamic body wakes on endpoint removal");
    p::physics_destroy(w);check(a::asset_release(as.server,h)==a::ASSET_OK,"release last source");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void textured_native(){
    auto f=fixture();const auto as=assets();
    const a::TexturedMeshVertex vertices[]{
        {{{0,0,0},{1,1,1},{0,1,0}},{0,0}},{{{1,0,0},{1,1,1},{0,1,0}},{1,0}},
        {{{0,1,0},{1,1,1},{0,1,0}},{0,1}},{{{0,0,1},{1,1,1},{0,1,0}},{1,1}}
    };
    uint8_t bytes[16+sizeof(vertices)]{};check(a::mesh_asset_encode(bytes,sizeof(bytes),vertices,4,1,nullptr,0,true),"encode real textured native asset");
    a::AssetHandle h{};check(a::asset_request_memory(as.server,as.type,"textured.mesh",0,bytes,sizeof(bytes),&h)==a::ASSET_OK,"typed native memory request");pump(as);
    const auto ent=spawn_hull(f,source("textured.mesh",h),{0,0,0});
    auto cfg=hull_config(as,1,1);cfg.mesh_colliders.max_vertices=4;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"textured native body");steps(w,1);
    check(ray(w,{.2f,3,.2f},{.2f,-1,.2f}).entity==ent&&!ray(w,{.8f,3,.8f},{.8f,-1,.8f}).hit,"textured CPU layout position extraction and actual hull geometry");
    a::TexturedMeshVertex animated[8]{};memcpy(animated,vertices,sizeof(vertices));memcpy(animated+4,vertices,sizeof(vertices));
    uint8_t frames[16+sizeof(animated)]{};
    check(a::mesh_asset_encode(frames,sizeof(frames),animated,4,2,nullptr,0,true)&&
        a::asset_reload_memory(as.server,h,frames,sizeof(frames))==a::ASSET_OK,"valid multi-frame CPU source");pump(as);
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&ray(w,{.2f,3,.2f},{.2f,-1,.2f}).entity==ent,"animated mesh is not a static convex volume");
    const auto primitive=sphere(.3f);check(e::ecs_set(f.ecs,ent,f.ids.collider,&primitive)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh,"unused authored source on primitive rejected");
    check(e::ecs_remove(f.ecs,ent,f.ids.mesh_source)==e::ECS_OK,"explicit source removal");steps(w,1);
    check(!p::physics_stats(w).convex_shapes&&ray(w,{0,3,0},{0,-1,0}).entity==ent,"real replacement with primitive frees shared hull");
    p::physics_destroy(w);check(a::asset_release(as.server,h)==a::ASSET_OK,"release textured source");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}

void cache_reassignment(){
    auto f=fixture();const auto as=assets();const auto ha=request(as,"a.obj"),hb=request(as,"b.obj",wider),hc=request(as,"c.obj",tetra);
    const auto first=spawn_hull(f,source("a.obj",ha),{0,0,0}),second=spawn_hull(f,source("b.obj",hb),{4,0,0});
    auto cfg=hull_config(as,3,2);cfg.gravity={};auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"two cache slots");
    steps(w,1);check(observed.adds==2&&observed.slots[0]!=observed.slots[1],"distinct shape slots");
    const auto replacement=source("c.obj",hc);
    check(e::ecs_set(f.ecs,first,f.ids.mesh_source,&replacement)==e::ECS_OK,"replace one key at full capacity");
    steps(w,1);check(observed.adds==3&&observed.removes==1&&observed.slots[2]==observed.slots[0]&&
        ray(w,{4.8f,3,.8f},{4.8f,-1,.8f}).entity==second,"old slot reused without changing surviving second geometry");
    check(a::asset_reload_memory(as.server,hb,tetra,sizeof(tetra)-1)==a::ASSET_OK&&
          a::asset_reload_memory(as.server,hc,wider,sizeof(wider)-1)==a::ASSET_OK,"two distinct revisions replace all keys");
    pump(as);steps(w,1);check(observed.adds==5&&observed.removes==3&&
        ray(w,{.8f,3,.8f},{.8f,-1,.8f}).entity==first&&!ray(w,{4.8f,3,.8f},{4.8f,-1,.8f}).hit,"two full-capacity replacements change actual geometry");
    const auto shared=source("c.obj",hc);check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&shared)==e::ECS_OK,"merge active shapes");
    steps(w,1);check(p::physics_stats(w).convex_shapes==1&&ray(w,{4.8f,3,.8f},{4.8f,-1,.8f}).entity==second,"merge two native shapes into one");
    p::physics_destroy(w);check(a::asset_release(as.server,ha)==a::ASSET_OK&&a::asset_release(as.server,hb)==a::ASSET_OK&&a::asset_release(as.server,hc)==a::ASSET_OK,"release sources");
    a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}

void invalid_and_capacity(){
    auto f=fixture();const auto as=assets(),other=assets();const auto h=request(as,"shape.obj"),foreign=request(other,"shape.obj");
    const auto h2=request(as,"other.obj",wider);
    auto src=source("shape.obj",h);const auto first=spawn_hull(f,src,{0,0,0},p::Motion3D::dynamic_body);
    const auto second=spawn_hull(f,src,{4,0,0});auto cfg=hull_config(as,3,1);cfg.gravity={};
    const p::Load3D load{{},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,first,f.ids.load,&load)==e::ECS_OK,"actual queued load");
    auto no_mesh=p::bullet_backend();no_mesh.capabilities&=~p::physics_convex_mesh;no_mesh.add_convex_mesh=nullptr;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,no_mesh),"missing hull capability");
    auto wrong_type=cfg;wrong_type.mesh_colliders.type=other.type;
    check(!p::physics_create(f.ecs,f.scene,f.ids,wrong_type,p::bullet_backend()),"foreign type");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"capacity world");
    a::AssetHandle loading{};check(a::asset_request_memory(as.server,as.type,"loading.obj",0,tetra,sizeof(tetra)-1,&loading)==a::ASSET_OK,"unpublished actual source");
    auto wrong=source("loading.obj",loading);
    check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&wrong)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"initial loading source cannot mutate solver");
    pump(as);check(a::asset_release(as.server,loading)==a::ASSET_OK,"release unused source");
    const auto nonportable=request(as,"bad:shape.obj");
    wrong=source("bad:shape.obj",nonportable);
    check(a::asset_get(as.server,nonportable,as.type)&&e::ecs_set(f.ecs,first,f.ids.mesh_source,&wrong)==e::ECS_OK&&
          p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"native source also requires the canonical portable schema");
    check(e::ecs_set(f.ecs,first,f.ids.mesh_source,&src)==e::ECS_OK&&a::asset_release(as.server,nonportable)==a::ASSET_OK,"restore portable source");
    wrong=source("shape.obj",foreign);
    check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&wrong)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"foreign handle refused before any create");
    wrong=source("other.obj",h);
    check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&wrong)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"mismatched author path refused");
    wrong=source("shape.obj",h,1);
    check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&wrong)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"mismatched variant refused");
    wrong=source("other.obj",h2);
    check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&wrong)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::mesh_capacity&&!observed.adds&&!p::physics_stats(w).bodies,"distinct budget preflight");
    check(static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,first,f.ids.load))->impulse.x==2&&velocity(f,first).linear.x==0,"preflight preserves actual queued load and pose");
    check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&src)==e::ECS_OK,"share exact asset");steps(w,1);
    check(fabsf(velocity(f,first).linear.x-1)<.01f&&static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,first,f.ids.load))->impulse.x==0,"retry actual impulse once");
    const auto different=hull(.01f);
    check(e::ecs_set(f.ecs,second,f.ids.collider,&different)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::mesh_capacity&&!observed.removes,"margin counts as distinct shape");
    p::physics_destroy(w);const auto original=hull();check(e::ecs_set(f.ecs,second,f.ids.collider,&original)==e::ECS_OK,"restore margin");
    cfg.mesh_colliders.max_vertices=4;w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"vertex budget world");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"actual OBJ has expanded vertices beyond explicit count budget");
    p::physics_destroy(w);
    cfg.mesh_colliders.max_vertices=128;w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"failure world");observed.fail_second=true;
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted,"failure after first actual shared body create faults safely");
    p::physics_destroy(w);a::asset_server_destroy(as.server);a::asset_server_destroy(other.server);e::ecs_destroy(f.ecs);
}
}
int main(){source_and_revision();attached_reload();textured_native();cache_reassignment();invalid_and_capacity();puts("Physics asset convex geometry PASS");}
