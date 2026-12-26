#include "test_fixture.hpp"
#include "veingine/physics/jolt.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;

static p::PhysicsConfig jolt_config(uint32_t capacity){
    auto c=config(capacity);
    // Explicit solver budget for this small fixture, not runtime defaults.
    c.solver_resources={128,128,1024*1024};
    return c;
}
static void collision(){
    auto f=fixture();
    const auto backend=p::jolt_backend();
    check(p::physics_backend_valid(backend)&&backend.capabilities==(p::physics_rays|p::physics_loads|
        p::physics_solver_resources),"Jolt capability table matches actual implementation");
    check(!p::physics_create(f.ecs,f.scene,f.ids,config(8),backend),"missing solver resources refused");
    auto invalid=jolt_config(8);invalid.solver_resources.max_body_pairs=0;
    check(!p::physics_create(f.ecs,f.scene,f.ids,invalid,backend),"partial native resources refused");
    invalid=jolt_config(8);invalid.max_contact_pairs=1;
    check(!p::physics_create(f.ecs,f.scene,f.ids,invalid,backend),"unsupported contact lifecycle fails closed");
    auto old=backend;--old.version;
    check(!p::physics_create(f.ecs,f.scene,f.ids,jolt_config(8),old),"old ABI invalid");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,jolt_config(8),backend);
    check(w,"actual Jolt world");
    // All 32 bits preserved, including Jolt's otherwise reserved all-one packed layer.
    const uint32_t high=0x80000000u;
    const auto floor=spawn(f,body(p::Motion3D::static_body,high,high),box({10,.5f,10}),{0,-.5f,0});
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body,high,high),sphere(.5f),{0,4,0});
    const auto ghost=spawn(f,body(p::Motion3D::dynamic_body,2,2),sphere(.5f),{3,4,0});
    const auto kin=spawn(f,body(p::Motion3D::kinematic_body,UINT32_MAX,UINT32_MAX),box({.5f,.5f,.5f}),{-3,1,0});
    const p::Collider3D capsule{p::Shape3D::capsule_y,{.25f,.75f,0},0};
    const auto cap=spawn(f,body(p::Motion3D::dynamic_body,high,high),capsule,{6,4,0});
    steps(w,30);
    check(pose(f,ball).translation.y<3&&pose(f,ball).translation.y>1&&velocity(f,ball).linear.y<0,
        "real gravity");
    steps(w,150);
    const auto landed=pose(f,ball);
    check(fabsf(landed.translation.y-.5f)<.05f&&fabsf(velocity(f,ball).linear.y)<.1f,"actual sphere-floor contact");
    check(fabsf(pose(f,cap).translation.y-1)<.06f,"actual native capsule-floor contact");
    check(pose(f,ghost).translation.y<0,"bilateral collision masks");
    auto hit=ray(w,{0,5,0},{0,-1,0},high,high);
    check(hit.hit&&hit.entity==ball&&fabsf(hit.position.y-1)<.05f&&hit.normal.y>.9f,"native Jolt ray identifies ball");
    hit=ray(w,{-3,4,0},{-3,-1,0},UINT32_MAX,UINT32_MAX);
    check(hit.hit&&hit.entity==kin,"full masks including reserved sentinel preserved");
    check(!ray(w,{0,5,0},{0,-1,0},2,2).hit,"ray excludes disallowed layers");
    check(ray(w,{9,2,0},{9,-1,0},high,high).entity==floor,"actual static floor ray");
    p::PhysicsHit3D sensor_hit{};
    check(p::physics_raycast(w,{{0,5,0},{0,-1,0},high,high,p::SensorRayMode::only},&sensor_hit).status==p::PhysicsStatus::unsupported&&
          !sensor_hit.hit,"no false sensor hits");
    const auto stats=p::physics_stats(w);
    auto transform=pose(f,kin);transform.translation.x=-4;
    check(e::ecs_set(f.ecs,kin,f.scene.local,&transform)==e::ECS_OK,"author kinematic pose");
    steps(w,1);check(ray(w,{-4,4,0},{-4,-1,0},1,1).entity==kin,"kinematic pose updated");
    const auto larger=sphere(.8f);
    check(e::ecs_set(f.ecs,ball,f.ids.collider,&larger)==e::ECS_OK,"shape replacement");
    steps(w,150);check(fabsf(pose(f,ball).translation.y-.8f)<.05f,"actual updated radius");
    check(e::ecs_despawn(f.ecs,kin)==e::ECS_OK,"despawn");
    p::PhysicsHit3D stale{};
    check(p::physics_raycast(w,{{-4,4,0},{-4,-1,0},1,1},&stale).status==p::PhysicsStatus::stale&&!stale.hit,
          "stale hit refused before sync");
    const auto reuse=spawn(f,body(p::Motion3D::kinematic_body,UINT32_MAX,UINT32_MAX),box({.5f,.5f,.5f}),{-4,3,0});
    check(reuse.index==kin.index&&reuse.generation!=kin.generation,"ECS generation reuse");
    steps(w,1);
    check(ray(w,{-4,5,0},{-4,-1,0},1,1).entity==reuse&&p::physics_stats(w).core_allocated_bytes==stats.core_allocated_bytes,
          "native slot reused with exact ECS identity and constant core workspace");
    // Second independent world must share only the native library lifecycle.
    auto other=fixture();auto *second=p::physics_create(other.ecs,other.scene,other.ids,jolt_config(2),backend);
    check(second,"second Jolt world");
    const auto separate=spawn(other,body(p::Motion3D::dynamic_body),sphere(.5f),{0,4,0});
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    steps(second,30);check(pose(other,separate).translation.y<3,"destroying first world does not invalidate second");
    p::physics_destroy(second);e::ecs_destroy(other.ecs);
    printf("Jolt: real floor, capsule, masks, ray, kinematic, shape replacement and generation reuse; landed y=%.5f core=%zu\n",
           double(landed.translation.y),stats.core_allocated_bytes);
}
static void loads(){
    auto f=fixture();auto cfg=jolt_config(3);cfg.gravity={};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());
    check(w,"Jolt runtime recreated after final teardown");
    const auto actor=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,0,0});
    const p::Load3D request{{2,0,0},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,actor,f.ids.load,&request)==e::ECS_OK,"actual load component");
    steps(w,1);
    const auto v=velocity(f,actor);
    check(fabsf(v.linear.x-(1.f+float(cfg.fixed_step_ns*1e-9)))<1e-4f,"actual force and impulse");
    const auto *remaining=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,actor,f.ids.load));
    check(remaining&&remaining->force.x==0&&remaining->impulse.x==0,"load consumed exactly once");
    steps(w,5);
    check(fabsf(velocity(f,actor).linear.x-v.linear.x)<1e-4f,"impulse not replayed");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static void exhaustion(){
    auto f=fixture();auto cfg=jolt_config(32);
    cfg.solver_resources.max_body_pairs=4;cfg.solver_resources.max_contact_constraints=4;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"limited Jolt world");
    e::EcsEntity first{};
    for(uint32_t i=0;i<32;++i){
        const auto ent=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{float(i%4)*.1f,2+float(i/4)*.01f,0});
        if(!i)first=ent;
    }
    const auto original=pose(f,first);
    const auto r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&
        pose(f,first).translation.y==original.translation.y&&velocity(f,first).linear.y==0,
        "real native pair/contact capacity failure faults without ECS publication");
    check(p::physics_step(w).status==p::PhysicsStatus::faulted,"failed solver cannot replay");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
int main(){collision();loads();exhaustion();puts("Jolt independent ECS backend PASS");}
