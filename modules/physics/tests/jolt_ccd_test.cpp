#include "mesh_test_fixture.hpp"
#include "../src/jolt_internal.hpp"
#include <Jolt/Physics/Body/BodyLock.h>

namespace p=veingine::physics;
using namespace veingine::physics::test;
namespace {
p::PhysicsConfig cast_config(uint32_t count){
    auto cfg=config(count);cfg.gravity={};cfg.solver_resources={128,128,1024*1024};
    cfg.linear_cast={.75f,.25f};return cfg;
}
void move(Fixture &f,e::EcsEntity ent,s::Vec3 where,s::Vec3 speed){
    auto t=pose(f,ent);t.translation=where;t.rotation={0,0,0,1};
    const p::Velocity3D v{speed,{}};
    check(e::ecs_set(f.ecs,ent,f.scene.local,&t)==e::ECS_OK&&
          e::ecs_set(f.ecs,ent,f.ids.velocity,&v)==e::ECS_OK,"authored pose/speed");
}
void opt_in(Fixture &f,e::EcsEntity ent){check(e::ecs_add(f.ecs,ent,f.ids.ccd_linear_cast,nullptr)==e::ECS_OK,"actual linear cast tag");}
struct Probe {void *ctx{};uint32_t adds{},removes{},enabled{},disabled{},mover_slot{};};
Probe observed{};
void *capture_create(const p::PhysicsConfig &cfg){observed.ctx=p::jolt_backend().create(cfg);return observed.ctx;}
bool capture_add(void *ctx,uint32_t slot,const p::RigidBody3D &b,const p::Collider3D &c,const p::BodyState3D &s,bool sensor){
    ++observed.adds;if(b.motion==p::Motion3D::dynamic_body)observed.mover_slot=slot;
    return p::jolt_backend().add(ctx,slot,b,c,s,sensor);
}
void capture_remove(void *ctx,uint32_t slot){++observed.removes;p::jolt_backend().remove(ctx,slot);}
bool capture_quality(void *ctx,uint32_t slot,bool enabled){
    if(enabled)++observed.enabled;else ++observed.disabled;
    return p::jolt_backend().configure_linear_cast(ctx,slot,enabled);
}
p::Backend3D observed_backend(){
    observed={};auto b=p::jolt_backend();b.create=capture_create;b.add=capture_add;b.remove=capture_remove;b.configure_linear_cast=capture_quality;return b;
}
JPH::BodyID native_id(){auto &c=*static_cast<p::jolt_detail::Context *>(observed.ctx);return c.slots[observed.mover_slot];}
JPH::EMotionQuality actual_quality(){
    auto &c=*static_cast<p::jolt_detail::Context *>(observed.ctx);
    return c.system.GetBodyInterface().GetMotionQuality(native_id());
}
void native_lifecycle(){
    auto f=fixture();auto cfg=cast_config(2);
    const auto wall=spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{});
    auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,observed_backend());check(w,"native optional linear cast world");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);const auto discrete=pose(f,mover).translation.x;
    const auto first=native_id();
    check(discrete>.8f&&actual_quality()==JPH::EMotionQuality::Discrete&&!p::physics_stats(w).ccd_bodies,"actual discrete tunnels");
    opt_in(f,mover);move(f,mover,{-1,0,0},{120,0,0});steps(w,1);
    const auto continuous=pose(f,mover).translation.x;
    check(continuous<-.1f&&continuous>-.4f&&fabsf(velocity(f,mover).linear.x)<1&&
        p::physics_stats(w).ccd_bodies==1&&actual_quality()==JPH::EMotionQuality::LinearCast&&first==native_id()&&observed.adds==2&&observed.enabled==1,
        "real native CCD stops fast body without re-creation");
    steps(w,2);check(pose(f,mover).translation.x<0&&observed.enabled==1,"unchanged CCD no repeated configure");
    check(e::ecs_remove(f.ecs,mover,f.ids.ccd_linear_cast)==e::ECS_OK,"remove authored tag");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);
    check(pose(f,mover).translation.x>.8f&&first==native_id()&&actual_quality()==JPH::EMotionQuality::Discrete&&observed.disabled==1&&!p::physics_stats(w).ccd_bodies,"disable actual native quality in place");
    opt_in(f,mover);const auto capsule=p::Collider3D{p::Shape3D::capsule_y,{.15f,.35f,0},0};
    check(e::ecs_set(f.ecs,mover,f.ids.collider,&capsule)==e::ECS_OK,"replace actual shape with capsule");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);
    check(actual_quality()==JPH::EMotionQuality::LinearCast&&native_id()!=first&&observed.enabled==2&&observed.removes==1&&pose(f,mover).translation.x<-.1f,"replacement new native body retains authored opt-in");
    const auto old=mover;check(e::ecs_despawn(f.ecs,mover)==e::ECS_OK,"remove CCD mover");
    mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
    check(mover.index==old.index&&mover.generation!=old.generation,"reused exact ECS index");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);
    check(pose(f,mover).translation.x>.8f&&actual_quality()==JPH::EMotionQuality::Discrete&&!p::physics_stats(w).ccd_bodies&&e::ecs_alive(f.ecs,wall),"no stale native CCD on reuse");
    printf("Jolt linear cast: discrete x=%.5f native CCD x=%.5f; toggle, replace, recycle; native configure count %u/%u\n",double(discrete),double(continuous),observed.enabled,observed.disabled);
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void full_shape_off_axis(){
    auto f=fixture();auto cfg=cast_config(2);
    const auto wall=spawn(f,body(p::Motion3D::static_body),box({.025f,.12f,.12f}),{0,.65f,0});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),box({.15f,.8f,.2f}),{-1,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,observed_backend());check(w,"off-axis small wall");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);check(pose(f,mover).translation.x>.8f,"discrete long box tunnels");
    const p::Sweep3D proxy{sphere(.15f),{-1,0,0},{1,0,0},{0,0,0,1},1,1};
    p::PhysicsHit3D hit{};
    check(p::physics_sweep(w,proxy,&hit,mover).status==p::PhysicsStatus::ok&&!hit.hit,"inscribed sphere genuinely misses off-axis target");
    opt_in(f,mover);move(f,mover,{-1,0,0},{120,0,0});
    // The eccentric impact genuinely injects angular speed greater than the
    // deliberately limited initial fixture (100 rad/s). No silent clamp
    // or failed-step ECS publication: the actual native world is faulted.
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&
        pose(f,mover).translation.x==-1&&velocity(f,mover).linear.x==120&&velocity(f,mover).angular.z==0,"native over-limit impulse faults atomically");
    auto &c=*static_cast<p::jolt_detail::Context *>(observed.ctx);
    const float native_omega=c.system.GetBodyInterface().GetAngularVelocity(native_id()).GetZ();
    check(native_omega>cfg.limits.max_angular_speed,"actual native angular speed exceeds tighter budget");
    printf("Jolt eccentric collision native %.5f rad/s exceeds 100 rad/s budget, ECS unchanged\n",double(native_omega));
    p::physics_destroy(w);
    cfg.limits.max_angular_speed=180; // actual high-speed eccentric impact fixture, no changed geometry or timestep
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,observed_backend());check(w,"explicit wider angular budget for same measured impact");
    steps(w,1);const auto x=pose(f,mover).translation.x;
    check(x<-.07f&&x>-.5f&&fabsf(velocity(f,mover).angular.z-native_omega)<.01f&&e::ecs_alive(f.ecs,wall),"actual long box CCD hits off-axis target and retains genuine impulse");
    printf("Jolt full-shape off-axis box x=%.5f, exact inscribed sphere sweep misses\n",double(x));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
float policy_stop(float threshold,float penetration,bool fast){
    auto f=fixture();auto cfg=cast_config(2);cfg.linear_cast={threshold,penetration};
    const auto wall=spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{fast?-1.f:-.26f,0,0});opt_in(f,mover);
    move(f,mover,{fast?-1.f:-.26f,0,0},{fast?120.f:6.f,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,observed_backend());check(w,"explicit native cast policy");
    const auto &native=static_cast<p::jolt_detail::Context *>(observed.ctx)->system.GetPhysicsSettings();
    check(native.mLinearCastThreshold==threshold&&native.mLinearCastMaxPenetration==penetration,"exact authored native SDK ratios");
    steps(w,1);const float x=pose(f,mover).translation.x;
    check(e::ecs_alive(f.ecs,wall),"actual target retained");p::physics_destroy(w);e::ecs_destroy(f.ecs);return x;
}
void native_policy(){
    const float lower=policy_stop(.25f,.25f,false),upper=policy_stop(.75f,.25f,false);
    const float zero=policy_stop(.75f,0,true),slop=policy_stop(.75f,.25f,true);
    check(lower<upper-.01f&&fabsf(upper+.16f)<.005f&&fabsf(zero+.2f)<.005f&&fabsf(slop+.18f)<.005f,
        "actual native inner-radius threshold and penetration policy influence real step");
    printf("Jolt CCD threshold fraction .25/.75 x=%.5f/%.5f, penetration fraction 0/.25 x=%.5f/%.5f\n",double(lower),double(upper),double(zero),double(slop));
}
void dynamic_and_linked(){
    auto f=fixture();auto cfg=cast_config(2);
    const auto a=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{1,0,0});
    opt_in(f,a);opt_in(f,b);move(f,a,{-1,0,0},{120,0,0});move(f,b,{1,0,0},{-120,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"two actual moving CCD bodies");
    steps(w,1);const float ax=pose(f,a).translation.x,bx=pose(f,b).translation.x;
    check(ax<bx&&bx-ax>.24f&&bx-ax<.35f&&fabsf(velocity(f,a).linear.x+velocity(f,b).linear.x)<.01f&&
        fabsf(velocity(f,a).linear.x)<1&&fabsf(velocity(f,b).linear.x)<1,"relative native cast prevents swap and preserves zero total momentum");
    printf("Jolt relative CCD actual pair x=%.5f/%.5f\n",double(ax),double(bx));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    float stops[2]{};
    for(uint32_t collide=0;collide<2;++collide){
        f=fixture();cfg=cast_config(2);cfg.max_constraints=1;cfg.max_constraint_anchor=64;
        const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
        const auto target=spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{});
        opt_in(f,mover);move(f,mover,{-1,0,0},{120,0,0});
        // A far pivot leaves the movement nearly tangential in this tick,
        // keeping a genuine native joint active while crossing the wall.
        const p::Constraint3D joint{p::ConstraintKind3D::point,bool(collide),{1,50,0},{0,50,0}};
        const p::ConstraintBodies3D ends{mover,target};e::EcsEntity edge{};
        check(e::ecs_spawn(f.ecs,{&f.ids.constraint,1},&edge)==e::ECS_OK&&
              e::ecs_set(f.ecs,edge,f.ids.constraint,&joint)==e::ECS_OK&&e::ecs_set(f.ecs,edge,f.ids.constraint_bodies,&ends)==e::ECS_OK,"native connected pair");
        w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"CCD constrained pair");steps(w,1);
        check(p::physics_stats(w).constraints==1,"actual active native joint");
        stops[collide]=pose(f,mover).translation.x;p::physics_destroy(w);e::ecs_destroy(f.ecs);
    }
    printf("Jolt CCD connected collision off/on x=%.5f/%.5f\n",double(stops[0]),double(stops[1]));
    check(stops[0]>.8f&&stops[1]<-.1f,"native CCD respects actual joint collision rule");
}
void compound_target(){
    auto f=fixture();auto cfg=cast_config(2);cfg.compounds={1,2,2};
    const auto root=spawn(f,body(p::Motion3D::kinematic_body),{p::Shape3D::compound,{},0},{});
    const float heights[]{-1.f,1.f};for(float y:heights){
        e::EcsEntity child{};const s::Transform local{{0,y,0},{0,0,0,1},{1,1,1}};const s::Parent parent{root};const auto shape=box({.05f,.3f,.3f});
        check(e::ecs_spawn(f.ecs,{&f.ids.compound_child,1},&child)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.ids.collider,&shape)==e::ECS_OK&&
              e::ecs_set(f.ecs,child,f.scene.local,&local)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.scene.parent,&parent)==e::ECS_OK,"actual kinematic root children");
    }
    const auto actor=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});opt_in(f,actor);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"actual compound target");
    move(f,actor,{-1,0,0},{120,0,0});steps(w,1);check(pose(f,actor).translation.x>.8f,"actual gap passes without false native clamp");
    move(f,actor,{-1,1,0},{120,0,0});steps(w,1);check(pose(f,actor).translation.x<-.1f,"native CCD hits actual kinematic compound child");
    check(p::physics_stats(w).compounds==1&&p::physics_stats(w).compound_children==2,"compound root ownership retained");
    const auto dynamic=body(p::Motion3D::dynamic_body);
    check(e::ecs_set(f.ecs,root,f.ids.body,&dynamic)==e::ECS_OK,"author dynamic compound source");opt_in(f,root);
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!p::physics_stats(w).faulted&&
        p::physics_stats(w).compounds==1&&ray(w,{.04f,1.2f,1},{.04f,1.2f,-1}).entity==root,
        "compound target is supported, compound CCD source explicitly refused before retirement");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
bool count_event(void *user,const p::PhysicsContactEvent3D &){++*static_cast<uint32_t *>(user);return true;}
void filters_and_preflight(){
    auto f=fixture();auto cfg=cast_config(4);cfg.max_overlap_pairs=4;
    const uint32_t high=0x80000000u;
    const auto sensor=spawn(f,body(p::Motion3D::static_body,high,high),box({.05f,2,2}),{-.3f,0,0});
    check(e::ecs_add(f.ecs,sensor,f.ids.sensor,nullptr)==e::ECS_OK,"native sensor wall");
    const auto masked=spawn(f,body(p::Motion3D::static_body,high,1),box({.05f,2,2}),{.3f,0,0});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body,high,high),sphere(.15f),{-1,0,0});
    opt_in(f,mover);move(f,mover,{-1,0,0},{120,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,observed_backend());check(w,"sensor and bilateral layers");steps(w,1);
    uint32_t events=0;
    check(pose(f,mover).translation.x>.8f&&fabsf(velocity(f,mover).linear.x-120)<.002f&&
        p::physics_visit_overlap_events(w,count_event,&events).status==p::PhysicsStatus::ok&&!events&&e::ecs_alive(f.ecs,masked),
        "native CCD ignores sensors and one-way layer filter, no invented swept sensor event");
    const auto before=pose(f,mover);const p::Load3D load{{},{},{.1f,0,0},{}};
    check(e::ecs_add(f.ecs,mover,f.ids.load,&load)==e::ECS_OK&&e::ecs_add(f.ecs,mover,f.ids.sensor,nullptr)==e::ECS_OK,"invalid CCD sensor mover with pending impulse");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_ccd&&pose(f,mover).translation.x==before.translation.x&&
        observed.enabled==1&&!observed.removes&&!p::physics_stats(w).faulted&&p::physics_stats(w).ccd_bodies==1&&
        static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,mover,f.ids.load))->impulse.x==.1f,"invalid tag preserves previous native state and load");
    check(e::ecs_remove(f.ecs,mover,f.ids.sensor)==e::ECS_OK,"restore solid");
    opt_in(f,masked);check(p::physics_step(w).status==p::PhysicsStatus::invalid_ccd,"static CCD target cannot be source");
    check(e::ecs_remove(f.ecs,masked,f.ids.ccd_linear_cast)==e::ECS_OK,"remove invalid static source");
    const auto kinematic=spawn(f,body(p::Motion3D::kinematic_body),box({.15f,.2f,.2f}),{10,0,0});opt_in(f,kinematic);
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_ccd,"kinematic CCD source rejected");
    check(e::ecs_remove(f.ecs,kinematic,f.ids.ccd_linear_cast)==e::ECS_OK,"restore kinematic");
    const p::Ccd3D proxy{.1f,.1f};check(e::ecs_add(f.ecs,mover,f.ids.ccd,&proxy)==e::ECS_OK&&
        p::physics_step(w).status==p::PhysicsStatus::unsupported,"swept sphere policy never silently mapped to Jolt");
    check(e::ecs_remove(f.ecs,mover,f.ids.ccd)==e::ECS_OK,"remove incompatible policy");
    steps(w,1);check(static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,mover,f.ids.load))->impulse.x==0,"pending impulse consumed once");
    p::physics_destroy(w);
    cfg.linear_cast={};w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"world without explicit policy");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!p::physics_stats(w).bodies,"tag requires explicit world policy");p::physics_destroy(w);
    cfg.linear_cast={0,.25f};check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend()),"partial linear cast configuration rejected");
    check(!p::linear_cast_config_valid({NAN,.1f})&&!p::linear_cast_config_valid({.1f,INFINITY})&&!p::linear_cast_config_valid({1.1f,0})&&!p::linear_cast_config_valid({.75f,-.1f}),"nonfinite/out-of-range ratios rejected");
    cfg.linear_cast={1e-40f,.25f};w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"tiny explicitly authored config");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_ccd&&!p::physics_stats(w).bodies,"native threshold square underflow rejected before mutation");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void hull_target(){
    auto f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    const auto h=request_mesh(as,"ccd-target-hull.obj",mesh,sizeof(mesh)-1);
    const auto target=spawn_mesh(f,source("ccd-target-hull.obj",h),{p::Shape3D::convex_mesh,{},0},{});
    const auto actor=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,.2f,.2f});
    auto cfg=mesh_config(as,2,1);cfg.gravity={};cfg.linear_cast={.75f,.25f};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"actual native zero-margin convex target");
    move(f,actor,{-1,.2f,.2f},{120,0,0});steps(w,1);check(pose(f,actor).translation.x>.8f,"discrete crosses actual tetrahedron");
    opt_in(f,actor);move(f,actor,{-1,.2f,.2f},{120,0,0});steps(w,1);
    const auto impact=pose(f,actor).translation.x;check(impact<-.08f&&impact>-.3f,"native full-shape cast hits actual convex hull face");
    move(f,actor,{-1,.8f,.8f},{120,0,0});steps(w,1);
    check(pose(f,actor).translation.x>.8f&&e::ecs_alive(f.ecs,target),"path inside native hull AABB but outside true hull passes");
    printf("Jolt convex target native CCD x=%.5f; true AABB gap passes\n",double(impact));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);check(a::asset_release(as.server,h)==a::ASSET_OK,"release target hull");a::asset_server_destroy(as.server);
}
void unsupported_hull_source(){
    auto f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 0 0\nv 2 0 0\nv 0 2 0\nv 0 0 2\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    const auto h=request_mesh(as,"ccd-hull.obj",mesh,sizeof(mesh)-1);
    const auto actor=spawn_mesh(f,source("ccd-hull.obj",h),{p::Shape3D::convex_mesh,{},0},{},p::Motion3D::dynamic_body);
    opt_in(f,actor);auto cfg=mesh_config(as,1,1);cfg.gravity={};cfg.linear_cast={.75f,.25f};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"valid hull with unsupported linear cast source");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!p::physics_stats(w).bodies&&!p::physics_stats(w).faulted,"no unproved native hull inner-radius policy");
    check(e::ecs_remove(f.ecs,actor,f.ids.ccd_linear_cast)==e::ECS_OK,"remove unsupported source tag");steps(w,1);
    check(p::physics_stats(w).convex_shapes==1&&!p::physics_stats(w).ccd_bodies,"same actual hull supported when discrete");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);check(a::asset_release(as.server,h)==a::ASSET_OK,"release source");a::asset_server_destroy(as.server);
}
bool reject(void *,uint32_t,bool){return false;}
void fault_and_mesh(){
    auto f=fixture();auto cfg=cast_config(1);
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{});opt_in(f,mover);
    const p::Load3D load{{},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,mover,f.ids.load,&load)==e::ECS_OK,"pending before native refusal");
    auto b=p::jolt_backend();b.configure_linear_cast=reject;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,b);check(w,"fault injection");
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&!p::physics_stats(w).ccd_bodies&&
        pose(f,mover).translation.x==0&&static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,mover,f.ids.load))->impulse.x==2,"no partial ECS commit on native failure");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 -2 -2\nv 0 2 -2\nv 0 2 2\nv 0 -2 2\nf 1 3 2\nf 1 4 3\n";
    const auto h=request_mesh(as,"ccd-wall.obj",mesh,sizeof(mesh)-1);
    const auto wall=spawn_mesh(f,source("ccd-wall.obj",h),{p::Shape3D::triangle_mesh,{},0},{});
    const auto actor=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});opt_in(f,actor);
    cfg=mesh_config(as,2,1,2);cfg.gravity={};cfg.linear_cast={.75f,.25f};
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"actual native CCW triangle target");
    move(f,actor,{-1,.5f,0},{120,0,0});steps(w,1);const float stopped=pose(f,actor).translation.x;
    check(stopped<-.08f&&stopped>-.4f,"actual front-face triangle target blocks CCD");
    move(f,actor,{1,.5f,0},{-120,0,0});steps(w,1);
    const float back=pose(f,actor).translation.x;check(back<-.8f,"native back-face triangle does not clamp CCD");
    check(e::ecs_despawn(f.ecs,wall)==e::ECS_OK,"remove native triangle");
    move(f,actor,{-1,.5f,0},{120,0,0});steps(w,1);check(pose(f,actor).translation.x>.8f,"no stale cast after mesh removal");
    printf("Jolt triangle CCD front x=%.5f back x=%.5f\n",double(stopped),double(back));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);check(a::asset_release(as.server,h)==a::ASSET_OK,"release source");a::asset_server_destroy(as.server);
}
}
int main(){native_lifecycle();full_shape_off_axis();native_policy();dynamic_and_linked();compound_target();filters_and_preflight();hull_target();unsupported_hull_source();fault_and_mesh();puts("Jolt native full-shape linear cast PASS");}
