#include "mesh_test_fixture.hpp"
#if defined(VEINGINE_TEST_JOLT_HULL)
#include "../src/jolt_internal.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#endif
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
// Actual tetrahedron is deliberately not its AABB: the slanted face
// x+y+z=1 excludes a ray well inside its bounding box.
constexpr char tetra[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
constexpr char wider[]="v 0 0 0\nv 2 0 0\nv 0 2 0\nv 0 0 2\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
constexpr char planar[]="v 0 0 0\nv 1 0 1\nv 0 1 1\nv 1 1 2\nf 1 2 3\nf 2 4 3\n";
a::AssetHandle request(Assets as,const char *key,const char *obj=tetra,uint64_t variant=0){return request_mesh(as,key,obj,strlen(obj),variant);}
p::Collider3D hull(float margin=0){return {p::Shape3D::convex_mesh,{},margin};}
e::EcsEntity spawn_hull(Fixture &f,const p::MeshColliderSource3D &value,s::Vec3 at,p::Motion3D motion=p::Motion3D::static_body,float margin=0){
    return spawn_mesh(f,value,hull(margin),at,motion);
}
void source_and_revision(){
    auto f=fixture();const auto as=assets();const auto h=request(as,"tetra.obj",tetra,7);
    check(a::asset_matches_key(as.server,h,as.type,"tetra.obj",sizeof("tetra.obj")-1,7)&&!a::asset_matches_key(as.server,h,as.type,"tetra.obj",sizeof("tetra.obj")-1,0)&&
          !a::asset_matches_key(as.server,h,as.type,"Tetra.obj",sizeof("Tetra.obj")-1,7),"exact typed path and variant");
    auto src=source("tetra.obj",h,7);
    const auto first=spawn_hull(f,src,{0,0,0}),second=spawn_hull(f,src,{4,0,0});
    auto cfg=mesh_config(as,4,1);cfg.gravity={};auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"shared hull world");
    steps(w,1);check(observed.adds==2&&observed.slots[0]==observed.slots[1]&&p::physics_stats(w).convex_shapes==1,"two native bodies share one actual shape slot");
#if defined(VEINGINE_TEST_JOLT_HULL)
    {
        auto &native=*static_cast<p::jolt_detail::Context *>(observed.native);
        JPH::BodyLockRead a(native.system.GetBodyLockInterface(),native.slots[observed.body_slots[0]]);
        check(a.SucceededAndIsInBroadPhase(),"first native hull body");
        const auto *shape=a.GetBody().GetShape();a.ReleaseLock();
        const JPH::BodyLockRead b(native.system.GetBodyLockInterface(),native.slots[observed.body_slots[1]]);
        check(b.SucceededAndIsInBroadPhase()&&shape==b.GetBody().GetShape()&&
              shape->GetCenterOfMass()==JPH::Vec3::sZero()&&observed.prepares==1,
              "actual native hull pointer shared, authored COM preserved, single preparation");
    }
#endif
    const auto hit=ray(w,{.2f,3,.2f},{.2f,-1,.2f});
    check(hit.hit&&hit.entity==first&&fabsf(hit.position.y-.6f)<.03f,"actual tetrahedron slope ray");
    check(!ray(w,{.8f,3,.8f},{.8f,-1,.8f}).hit,"inside AABB but outside convex hull misses");
    check(ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).entity==second,"same shared geometry translated");
    steps(w,3);check(observed.adds==2&&observed.removes==0&&(!real_mesh_backend().prepare_mesh||observed.prepares==1),"unchanged shape does not rebuild");
    check(e::ecs_despawn(f.ecs,first)==e::ECS_OK,"release first body");steps(w,1);
    check(observed.removes==1&&ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).entity==second,"other body retains native shared shape");
    // A changed margin is a distinct asset-derived shape; same cap can be
    // reused after retiring the previous one.
    const auto with_margin=hull(.03f);check(e::ecs_set(f.ecs,second,f.ids.collider,&with_margin)==e::ECS_OK,"explicit hull margin");
    const bool margin=(real_mesh_backend().capabilities&p::physics_convex_mesh)!=0;
    if(margin){steps(w,1);check(observed.adds==3&&observed.removes==2,"margin rebuild");}
    else{
        check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!p::physics_stats(w).faulted&&observed.adds==2&&observed.removes==1,
            "outward margin unsupported before any native body mutation");
        const auto zero=hull();check(e::ecs_set(f.ecs,second,f.ids.collider,&zero)==e::ECS_OK,"restore zero margin");
    }
    const uint32_t base_adds=margin?3u:2u,base_removes=margin?2u:1u;
    check(a::asset_reload_memory(as.server,h,wider,sizeof(wider)-1)==a::ASSET_OK,"actual pending asset reload");
    steps(w,1);check(observed.adds==base_adds,"pending reload retains old published geometry");
    pump(as);steps(w,1);
    const auto reload_hit=ray(w,{4.8f,3,.8f},{4.8f,-1,.8f});
    check(reload_hit.hit&&reload_hit.entity==second&&fabsf(reload_hit.position.y-.4f)<.12f&&observed.adds==base_adds+1&&observed.removes==base_removes+1,
          "actual revision changes geometry without additional body");
    check(a::asset_reload_memory(as.server,h,"broken",6)==a::ASSET_OK,"failed asset reload");pump(as);steps(w,1);
    check(observed.adds==base_adds+1,"failed asset reload preserves revision");
    check(a::asset_reload_memory(as.server,h,planar,sizeof(planar)-1)==a::ASSET_OK,"valid render mesh but invalid convex volume");pump(as);
    const auto invalid=p::physics_step(w);check(invalid.status==p::PhysicsStatus::invalid_mesh&&invalid.entity==second&&observed.removes==base_removes+1&&
        ray(w,{4.8f,3,.8f},{4.8f,-1,.8f}).hit,"degenerate published geometry rejected before backend changes");
    check(a::asset_reload_memory(as.server,h,tetra,sizeof(tetra)-1)==a::ASSET_OK,"restore valid mesh");pump(as);steps(w,1);
    check(observed.adds==base_adds+2&&observed.removes==base_removes+2,"new exact valid revision restored");
    check(a::asset_release(as.server,h)==a::ASSET_OK,"caller drops final asset reference");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!p::physics_stats(w).faulted&&ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).hit,
        "stale source rejected; copied backend geometry safe");
    const auto new_h=request(as,"tetra.obj",wider,7);
    check(new_h.slot==h.slot&&new_h.generation!=h.generation&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh,"reused asset slot never silently rebinds");
    src.handle=new_h;check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&src)==e::ECS_OK,"explicit generation rebind");steps(w,1);
    check(observed.adds==base_adds+3&&observed.removes==base_removes+3,"actual replacement after rebind");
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
    auto cfg=mesh_config(as,2,1);cfg.max_constraints=1;cfg.max_constraint_anchor=4;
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
    auto cfg=mesh_config(as,1,1);cfg.mesh_colliders.max_vertices=4;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,real_mesh_backend());check(w,"textured native body");steps(w,1);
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
    auto cfg=mesh_config(as,3,2);cfg.gravity={};auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"two cache slots");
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
    const auto second=spawn_hull(f,src,{4,0,0});auto cfg=mesh_config(as,3,1);cfg.gravity={};
    const p::Load3D load{{},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,first,f.ids.load,&load)==e::ECS_OK,"actual queued load");
    auto no_mesh=real_mesh_backend();no_mesh.capabilities&=~(p::physics_convex_mesh_any|p::physics_triangle_mesh_any|p::physics_triangle_edges);no_mesh.add_mesh=nullptr;no_mesh.prepare_mesh=nullptr;no_mesh.discard_prepared_meshes=nullptr;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,no_mesh),"missing hull capability");
    auto wrong_type=cfg;wrong_type.mesh_colliders.type=other.type;
    check(!p::physics_create(f.ecs,f.scene,f.ids,wrong_type,real_mesh_backend()),"foreign type");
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
    check(e::ecs_set(f.ecs,second,f.ids.collider,&different)==e::ECS_OK&&p::physics_step(w).status==((real_mesh_backend().capabilities&p::physics_convex_mesh)?p::PhysicsStatus::mesh_capacity:p::PhysicsStatus::unsupported)&&!observed.removes,"margin counts as distinct shape or is explicitly unsupported");
    p::physics_destroy(w);const auto original=hull();check(e::ecs_set(f.ecs,second,f.ids.collider,&original)==e::ECS_OK,"restore margin");
    cfg.mesh_colliders.max_vertices=4;w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"vertex budget world");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"actual OBJ has expanded vertices beyond explicit count budget");
    p::physics_destroy(w);
    cfg.mesh_colliders.max_vertices=128;w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"failure world");observed.fail_second=true;
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted,"failure after first actual shared body create faults safely");
    p::physics_destroy(w);a::asset_server_destroy(as.server);a::asset_server_destroy(other.server);e::ecs_destroy(f.ecs);
}
#if defined(VEINGINE_TEST_JOLT_HULL)
void native_preflight_failure(){
    auto f=fixture();const auto as=assets();const auto h=request(as,"old.obj"),wide=request(as,"wide.obj",wider);
    // More than 256 source vertices is legitimate if duplicate/interior
    // positions can be represented exactly by the native hull. In contrast,
    // a sphere sampled at 257 distinct extreme points cannot fit its hull cap.
    constexpr uint32_t count=257;
    a::MeshVertex vertices[count]{};
    const s::Vec3 base[]{{0,0,0},{1,0,0},{0,1,0},{0,0,1}};
    for(uint32_t i=0;i<count;++i){const auto v=base[i%4];vertices[i]={{v.x,v.y,v.z},{1,1,1},{0,1,0}};}
    uint8_t bytes[16+sizeof(vertices)]{};
    check(a::mesh_asset_encode(bytes,sizeof(bytes),vertices,count,1,nullptr,0,false),"actual duplicate-rich source beyond native hull point cap");
    const auto duplicate=request_mesh(as,"duplicate.mesh",bytes,sizeof(bytes));
    // Fibonacci sphere: each distinct position is on a strictly convex
    // surface, so omitting a vertex actually changes its support geometry.
    constexpr double golden_angle=2.39996322972865332;
    for(uint32_t i=0;i<count;++i){
        const double y=1.0-2.0*(double(i)+.5)/count,r=sqrt(1-y*y),angle=i*golden_angle;
        vertices[i]={{float(r*cos(angle)),float(y),float(r*sin(angle))},{1,1,1},{0,1,0}};
    }
    check(a::mesh_asset_encode(bytes,sizeof(bytes),vertices,count,1,nullptr,0,false),"actual over-native-budget extreme geometry");
    const auto too_many=request_mesh(as,"large.mesh",bytes,sizeof(bytes));
    const auto first=spawn_hull(f,source("old.obj",h),{0,0,0},p::Motion3D::dynamic_body);
    const auto second=spawn_hull(f,source("old.obj",h),{4,0,0},p::Motion3D::dynamic_body);
    auto cfg=mesh_config(as,2,2,0,300);cfg.gravity={};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"native preflight world");
    steps(w,1);check(observed.prepares==1&&observed.adds==2,"shared initial native hull");
    const auto a=source("wide.obj",wide),b=source("large.mesh",too_many);
    check(e::ecs_set(f.ecs,first,f.ids.mesh_source,&a)==e::ECS_OK&&e::ecs_set(f.ecs,second,f.ids.mesh_source,&b)==e::ECS_OK,
          "submit two valid common geometry keys");
    const p::Load3D load{{},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,first,f.ids.load,&load)==e::ECS_OK,"queued load before native refusal");
    const auto result=p::physics_step(w);
    check(result.status==p::PhysicsStatus::invalid_mesh&&result.entity==second&&!p::physics_stats(w).faulted&&
        observed.prepares==3&&observed.adds==2&&observed.removes==0&&observed.discards==2,
        "native second key rejected, prepared first key discarded before retirement");
    check(velocity(f,first).linear.x==0&&pose(f,first).translation.x==0&&
        static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,first,f.ids.load))->impulse.x==2&&
        ray(w,{.2f,3,.2f},{.2f,-1,.2f}).entity==first&&!ray(w,{.8f,3,.8f},{.8f,-1,.8f}).hit,
        "old native geometry and authoritative load remain unchanged");
    const auto old=source("duplicate.mesh",duplicate);
    check(e::ecs_set(f.ecs,second,f.ids.mesh_source,&old)==e::ECS_OK,"repair with >256 source vertices but exact four-point hull");
    steps(w,1);
    check(observed.prepares==5&&observed.adds==4&&observed.removes==2&&fabsf(velocity(f,first).linear.x-1)<1e-5f&&
        !static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,first,f.ids.load))->impulse.x&&
        ray(w,{.8f,3,.8f},{.8f,-1,.8f}).entity==first&&
        ray(w,{4.2f,3,.2f},{4.2f,-1,.2f}).entity==second,"retry builds correct native keys including duplicate-rich source and consumes load once");
    printf("Jolt native preflight: 257 extreme points refused, 257 duplicate-rich source accepted, old bodies/queued load preserved\n");
    p::physics_destroy(w);check(a::asset_release(as.server,h)==a::ASSET_OK&&a::asset_release(as.server,wide)==a::ASSET_OK&&
        a::asset_release(as.server,too_many)==a::ASSET_OK&&a::asset_release(as.server,duplicate)==a::ASSET_OK,"release actual asset refs");
    a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void transformed_hull(){
    auto f=fixture();const auto as=assets();const auto h=request(as,"shape.obj");
    const auto actor=spawn_hull(f,source("shape.obj",h),{4,4,0},p::Motion3D::dynamic_body);
    const auto sensor=spawn(f,body(p::Motion3D::static_body),sphere(.05f),{3.8f,4.2f,.2f});
    check(e::ecs_add(f.ecs,sensor,f.ids.sensor,nullptr)==e::ECS_OK,"actual primitive sensor");
    auto transform=pose(f,actor);transform.rotation={0,0,.70710678118f,.70710678118f};
    check(e::ecs_set(f.ecs,actor,f.scene.local,&transform)==e::ECS_OK,"authored rotated noncentered hull");
    auto cfg=mesh_config(as,2,1);cfg.gravity={};cfg.max_overlap_pairs=2;cfg.max_query_hits=2;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual transformed hull world");
    steps(w,1);
    auto query_ray=[&](){p::PhysicsHit3D hit{};check(p::physics_raycast(w,{{3.8f,6,.2f},{3.8f,3,.2f},1,1,p::SensorRayMode::exclude},&hit).status==p::PhysicsStatus::ok,"real hull ray");return hit;};
    const auto hit=query_ray();
    check(hit.hit&&hit.entity==actor&&fabsf(hit.position.y-4.6f)<.002f,"asymmetric rotated hull keeps authored root geometry");
    auto &native=*static_cast<p::jolt_detail::Context *>(observed.native);
    {
        const JPH::BodyLockRead lock(native.system.GetBodyLockInterface(),native.slots[observed.body_slots[0]]);
        check(lock.SucceededAndIsInBroadPhase()&&lock.GetBody().GetCenterOfMassPosition().IsClose(JPH::RVec3(4,4,0),1e-8f),
            "native COM at authored ECS root, not automatic geometric recenter");
    }
    p::Sweep3D cast{sphere(.1f),{3.8f,6,.2f},{3.8f,3,.2f},{0,0,0,1},1,1,p::SensorRayMode::exclude};p::PhysicsHit3D sweep{};
    check(p::physics_sweep(w,cast,&sweep).status==p::PhysicsStatus::ok&&sweep.hit&&sweep.entity==actor,"actual sphere cast against native hull");
    cast.from.x=cast.to.x=3.2f;cast.from.z=cast.to.z=.8f;
    check(p::physics_sweep(w,cast,&sweep).status==p::PhysicsStatus::ok&&!sweep.hit,"sphere cast outside rotated hull");
    p::PhysicsVolumeHit3D hits[2]{};uint32_t count=0;
    p::OverlapQuery3D query{sphere(.05f),{{3.8f,4.2f,.2f},{0,0,0,1}},1,1,p::SensorRayMode::exclude};
    check(p::physics_query_overlap(w,query,hits,2,&count).status==p::PhysicsStatus::ok&&count==1&&hits[0].entity==actor&&
        p::physics_stats(w).overlap_pairs==1,"native volume and actual sensor overlap with hull");
    query.pose.translation={3.2f,4.8f,.8f};
    check(p::physics_query_overlap(w,query,hits,2,&count).status==p::PhysicsStatus::ok&&!count,"native volume outside actual hull");
    auto st=pose(f,sensor);st.translation=query.pose.translation;
    check(e::ecs_set(f.ecs,sensor,f.scene.local,&st)==e::ECS_OK,"move real sensor outside hull");steps(w,1);
    check(!p::physics_stats(w).overlap_pairs,"actual geometry sensor leaves hull");
    const p::Load3D load{{},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,actor,f.ids.load,&load)==e::ECS_OK,"actual hull COM impulse");steps(w,1);
    const auto v=velocity(f,actor);
    check(fabsf(v.linear.x-1)<1e-5f&&fabsf(v.angular.x)+fabsf(v.angular.y)+fabsf(v.angular.z)<1e-6f&&
        pose(f,actor).translation.x>4,"central native impulse does not add spurious torque");
    printf("Jolt rotated hull: ray y=%.5f, actual cast, volume, sensor exit and COM impulse vx=%.5f\n",double(hit.position.y),double(v.linear.x));
    p::physics_destroy(w);check(a::asset_release(as.server,h)==a::ASSET_OK,"release transformed source");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
#endif
}
int main(){source_and_revision();attached_reload();textured_native();cache_reassignment();invalid_and_capacity();
#if defined(VEINGINE_TEST_JOLT_HULL)
    native_preflight_failure();transformed_hull();
#endif
    puts("Physics asset convex geometry PASS");}
