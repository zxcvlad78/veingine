#include "test_fixture.hpp"
#include "veingine/physics/jolt.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/atomic.hpp"
#if defined(VEINGINE_TEST_JOLT_MUTEX_FAULTS)
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
namespace {
pthread_mutex_t *runtime_lock_target{};
bool capture_runtime_lock{},fail_runtime_lock{},fail_runtime_unlock{};
}
extern "C" int __real_pthread_mutex_lock(pthread_mutex_t *);
extern "C" int __real_pthread_mutex_unlock(pthread_mutex_t *);
extern "C" int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex){
    if(capture_runtime_lock&&!runtime_lock_target)runtime_lock_target=mutex;
    if(fail_runtime_lock&&mutex==runtime_lock_target)return EIO;
    return __real_pthread_mutex_lock(mutex);
}
extern "C" int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex){
    if(fail_runtime_unlock&&mutex==runtime_lock_target)return EIO;
    return __real_pthread_mutex_unlock(mutex);
}
#endif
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
#if defined(VEINGINE_TEST_JOLT_MUTEX_FAULTS)
template<typename Fn> static bool aborts(Fn fn){
    const pid_t child=fork();if(child<0)return false;
    if(child==0){const rlimit limit{0,0};setrlimit(RLIMIT_CORE,&limit);fn();_exit(91);}
    int status{};pid_t result;do{result=waitpid(child,&status,0);}while(result<0&&errno==EINTR);
    return result==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGABRT;
}
static void runtime_failures(){
    auto f=fixture();const auto backend=p::jolt_backend();const auto cfg=jolt_config(2);
    // Cold first lock is the global adapter mutex. Capture it only in this
    // single-thread fixture; subsequent injections never hit SDK locks.
    capture_runtime_lock=true;fail_runtime_lock=true;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);
    capture_runtime_lock=false;fail_runtime_lock=false;
    check(!w&&runtime_lock_target,"Jolt initial runtime lock failure returns without world");
    e::ecs_destroy(f.ecs);
    check(aborts([&](){
        auto child=fixture();fail_runtime_unlock=true;
        (void)p::physics_create(child.ecs,child.scene,child.ids,cfg,backend);
    }),"Jolt admitted initialization unlock failure fails-stop");
    check(aborts([&](){
        auto child=fixture();auto *world=p::physics_create(child.ecs,child.scene,child.ids,cfg,backend);
        if(!world)_exit(92);
        fail_runtime_lock=true;p::physics_destroy(world);
    }),"Jolt consuming release lock failure fails-stop");
    puts("Jolt runtime: recoverable cold lock failure and two admitted synchronization fault controls PASS");
}
#endif
namespace t=veingine::threading;
struct RuntimePair {
    t::AtomicWord32 ready[2]{},done[2]{};
    uint32_t completed[2]{};
};
static void runtime_owner(RuntimePair &pair,uint32_t index){
    for(uint32_t round=1;round<=4;++round){
        auto f=fixture();
        auto *w=p::physics_create(f.ecs,f.scene,f.ids,jolt_config(2),p::jolt_backend());
        check(w,"concurrent native Jolt world");
        const auto sphere_entity=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,4,0});
        t::atomic_store_release(pair.ready[index],round);
        while(t::atomic_load_acquire(pair.ready[1-index])<round)t::yield();
        // Both worlds own the shared SDK now. Each steps on its own thread;
        // the faster owner may destroy before the other completes.
        steps(w,30);
        check(pose(f,sphere_entity).translation.y<3&&pose(f,sphere_entity).translation.y>1&&
              velocity(f,sphere_entity).linear.y<0,"concurrent independent native gravity");
        p::physics_destroy(w);e::ecs_destroy(f.ecs);
        ++pair.completed[index];
        t::atomic_store_release(pair.done[index],round);
        while(t::atomic_load_acquire(pair.done[1-index])<round)t::yield();
        // Next round starts only after both previous worlds were destroyed.
    }
}
static void *runtime_worker(void *opaque){
    runtime_owner(*static_cast<RuntimePair *>(opaque),1);return nullptr;
}
static void parallel_runtime(){
    RuntimePair pair{};t::Thread worker{};
    check(!t::thread_start(&worker,runtime_worker,&pair),"Jolt worker started");
    runtime_owner(pair,0);
    check(!t::thread_join(&worker)&&pair.completed[0]==4&&pair.completed[1]==4,
          "eight worlds and four process runtime lifetimes");
    puts("Jolt runtime: eight actual independent worlds, four concurrent acquire/release cycles PASS");
}
static bool same_vec(s::Vec3 a,s::Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
static bool same_quat(s::Quaternion a,s::Quaternion b){return a.x==b.x&&a.y==b.y&&a.z==b.z&&a.w==b.w;}
static bool same_state(const p::BodyState3D &a,const p::BodyState3D &b){
    return same_vec(a.pose.translation,b.pose.translation)&&same_quat(a.pose.rotation,b.pose.rotation)&&
           same_vec(a.velocity.linear,b.velocity.linear)&&same_vec(a.velocity.angular,b.velocity.angular);
}
static void native_read_snapshot(){
    const auto backend=p::jolt_backend();auto cfg=jolt_config(3);cfg.gravity={};
    auto *context=backend.create(cfg);check(context,"native read context");
    const p::BodyState3D dynamic{{{2,3,4},{0,0,1,0}},{{2,-3,4},{.25f,0,-.5f}}};
    const p::BodyState3D stationary{{{-10,2,3},{0,0,1,0}},{}};
    const p::BodyState3D kinematic{{{10,2,3},{0,1,0,0}},{}};
    check(backend.add(context,0,body(p::Motion3D::dynamic_body),box({.4f,.7f,.5f}),dynamic,false)&&
          backend.add(context,1,body(p::Motion3D::static_body),sphere(.5f),stationary,false)&&
          backend.add(context,2,body(p::Motion3D::kinematic_body),box({.3f,.6f,.4f}),kinematic,false),
          "native staged read bodies");
    p::BodyState3D output{};
    check(backend.read(context,0,&output)&&same_state(output,dynamic),"staged dynamic pose and both velocities");
    check(backend.read(context,1,&output)&&same_state(output,stationary),"staged static zero velocities");
    check(backend.read(context,2,&output)&&same_state(output,kinematic),"staged kinematic pose and zero velocities");
    check(backend.step(context,float(double(cfg.fixed_step_ns)*1e-9))&&backend.read(context,0,&output)&&
          output.pose.translation.x>dynamic.pose.translation.x&&same_vec(output.velocity.linear,dynamic.velocity.linear)&&
          output.velocity.angular.z<0,"published native dynamic pose and velocities");
    check(backend.read(context,1,&output)&&same_state(output,stationary),"published static snapshot");
    auto moved=kinematic;moved.pose.translation.z=7;
    check(backend.write(context,2,moved)&&backend.read(context,2,&output)&&same_state(output,moved),"native kinematic write/read");
    backend.remove(context,0);
    check(!backend.read(context,0,&output)&&same_state(output,moved)&&!backend.read(context,3,&output)&&same_state(output,moved)&&
          !backend.read(context,1,nullptr),"absent slot and null output fail without modifying snapshot");
    check(backend.add(context,0,body(p::Motion3D::dynamic_body),sphere(.3f),dynamic,false)&&
          backend.read(context,0,&output)&&same_state(output,dynamic),"reused native slot staged read");
    backend.destroy(context);
    puts("Jolt: coherent native staged/published dynamic/static/kinematic snapshots and slot reuse PASS");
}
static void collision(){
    auto f=fixture();
    const auto backend=p::jolt_backend();
    check(p::physics_backend_valid(backend)&&backend.capabilities==(p::physics_rays|p::physics_loads|
        p::physics_solver_resources|p::physics_sweeps|p::physics_volume_queries|p::physics_sensors|p::physics_constraints|p::physics_convex_mesh_zero_margin|p::physics_triangle_front_faces|p::physics_compound|p::physics_ccd_linear_cast|p::physics_shared_jobs),"Jolt capability table matches actual implementation");
    auto old_table=backend;old_table.version=14;
    check(!p::physics_backend_valid(old_table),"obsolete ABI14 rejected");
    auto incomplete=backend;incomplete.discard_prepared_compounds=nullptr;
    check(!p::physics_backend_valid(incomplete),"partial compound staging callback set rejected");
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
    check(p::physics_raycast(w,{{0,5,0},{0,-1,0},high,high,p::SensorRayMode::only},&sensor_hit).status==p::PhysicsStatus::ok&&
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
static bool (*actual_add)(void *,uint32_t,const p::RigidBody3D &,const p::Collider3D &,const p::BodyState3D &,bool){};
static uint32_t attempted_adds{};
static bool fail_second_insert(void *world,uint32_t slot,const p::RigidBody3D &b,const p::Collider3D &c,const p::BodyState3D &state,bool sensor){
    if(++attempted_adds==2)return false;
    return actual_add(world,slot,b,c,state,sensor);
}
static void staged_fault(){
    auto f=fixture();auto cfg=jolt_config(4);auto backend=p::jolt_backend();
    actual_add=backend.add;attempted_adds=0;backend.add=fail_second_insert;
    const auto actor=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,4,0});
    spawn(f,body(p::Motion3D::static_body),sphere(.5f),{2,4,0});
    const p::Load3D request{{},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,actor,f.ids.load,&request)==e::ECS_OK,"staged fault actual pending load");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"staged fault world");
    const auto original=pose(f,actor);
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&attempted_adds==2&&
        p::physics_stats(w).faulted&&pose(f,actor).translation.y==original.translation.y&&velocity(f,actor).linear.x==0,
        "failure after native body creation faults without ECS publication");
    const auto *pending=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,actor,f.ids.load));
    check(pending&&pending->impulse.x==2,"failed insertion does not consume ECS load");
    p::physics_destroy(w); // first native body exists but has not entered broadphase
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"recreate after staged body teardown");
    steps(w,1);check(fabsf(velocity(f,actor).linear.x-1)<1e-5f,"new world applies preserved load once");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static void queries(){
    auto f=fixture();auto cfg=jolt_config(8);cfg.gravity={};cfg.max_query_hits=8;
    const auto wall=spawn(f,body(p::Motion3D::static_body),box({.1f,.5f,.5f}),{});
    const auto farther=spawn(f,body(p::Motion3D::static_body),box({.1f,.5f,.5f}),{2,0,0});
    const uint32_t high=0x80000000u;
    const auto filtered=spawn(f,body(p::Motion3D::static_body,high,high),sphere(.4f),{-2,0,0});
    const auto corner=spawn(f,body(p::Motion3D::static_body),sphere(.05f),{10.85f,.85f,.85f});
    const auto inside=spawn(f,body(p::Motion3D::static_body),sphere(.05f),{10.1f,.1f,.1f});
    const auto right=spawn(f,body(p::Motion3D::static_body),sphere(.05f),{14.6f,0,0});
    const auto up=spawn(f,body(p::Motion3D::static_body),sphere(.05f),{14,.6f,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"Jolt query world");steps(w,1);
    auto cast=[&](const p::Sweep3D &q,e::EcsEntity ignore={}){
        p::PhysicsHit3D h{};check(p::physics_sweep(w,q,&h,ignore).status==p::PhysicsStatus::ok,"real Jolt cast");return h;
    };
    p::Sweep3D q{sphere(.2f),{-3,0,0},{3,0,0},{0,0,0,1},1,1};
    const auto h=cast(q);
    check(h.hit&&h.entity==wall&&fabsf(h.fraction-.45f)<.005f&&fabsf(h.position.x+.1f)<.01f&&h.normal.x<-.98f,"target point and outward normal");
    check(cast(q,wall).entity==farther,"precise ignore selects farther");
    q.from.y=q.to.y=.65f;const auto grazing=cast(q);
    check(!ray(w,q.from,q.to).hit&&grazing.hit&&grazing.entity==wall&&grazing.normal.y>.4f,"curved edge actual geometry");
    q.from.y=q.to.y=.75f;check(!cast(q).hit,"separated cast misses");
    q.from.y=q.to.y=0;q.group=q.mask=high;
    check(cast(q).entity==filtered,"high filter bits");
    q.group=q.mask=1;q.shape=box({.4f,.1f,.1f});
    const auto long_box=cast(q);q.rotation={0,0,1,1};const auto rotated=cast(q);
    check(long_box.hit&&rotated.hit&&fabsf(long_box.fraction-2.5f/6)<.005f&&fabsf(rotated.fraction-2.8f/6)<.005f,"rotated actual box support");
    q.shape={p::Shape3D::capsule_y,{.2f,.4f,0},0};q.rotation={0,0,0,1};
    const auto vertical=cast(q);q.rotation={0,0,1,1};const auto horizontal=cast(q);
    check(vertical.hit&&horizontal.hit&&fabsf(vertical.fraction-.45f)<.005f&&fabsf(horizontal.fraction-2.3f/6)<.008f,"actual capsule half-height and orientation");
    q={sphere(.2f),{.15f,0,0},{3,0,0},{0,0,0,1},1,1};
    const auto initial=cast(q);check(initial.hit&&initial.entity==wall&&initial.fraction==0&&initial.normal.x>.9f,"starting overlap moving away");
    q.from={-3,0,0};q.mask=0;check(!cast(q).hit,"zero mask cast");q.mask=1;
    p::PhysicsVolumeHit3D hits[8]{};uint32_t count=0;
    auto volume=[&](const p::OverlapQuery3D &r,e::EcsEntity ignore={}){
        check(p::physics_query_overlap(w,r,hits,8,&count,ignore).status==p::PhysicsStatus::ok,"real native overlap");return count;
    };
    p::OverlapQuery3D v{sphere(3),{{},{0,0,0,1}},1,1};
    check(volume(v)==2&&hits[0].entity==wall&&hits[1].entity==farther,"sorted unique roots");
    check(volume(v,wall)==1&&hits[0].entity==farther,"overlap ignore");
    v.group=v.mask=high;check(volume(v)==1&&hits[0].entity==filtered,"bilateral high layer");
    v.group=1;check(!volume(v),"both group and mask must match");
    v.group=v.mask=1;v.shape=sphere(1);v.pose.translation={10,0,0};
    check(volume(v)==1&&hits[0].entity==inside&&hits[0].entity!=corner,"sphere AABB corner not geometric overlap");
    v={box({.8f,.15f,.15f}),{{14,0,0},{0,0,0,1}},1,1};
    check(volume(v)==1&&hits[0].entity==right,"actual oriented volume box");
    v.pose.rotation={0,0,1,1};check(volume(v)==1&&hits[0].entity==up,"normalized rotated box");
    v.shape={p::Shape3D::capsule_y,{.15f,.7f,0},0};v.pose.rotation={0,0,0,1};
    check(volume(v)==1&&hits[0].entity==up,"actual capsule volume");
    v.pose.rotation={0,0,1,1};check(volume(v)==1&&hits[0].entity==right,"rotated capsule volume");
    v={sphere(.1f),{{-2.5f,0,0},{0,0,0,1}},high,high};
    check(volume(v)==1&&hits[0].entity==filtered,"sphere exact boundary");
    v.pose.translation.x=-2.5002f;check(!volume(v),"positive separation excluded");
    v={sphere(3),{{},{0,0,0,1}},1,1};
    p::PhysicsVolumeHit3D unchanged[2]{{inside,true},{right,true}};
    unsigned char before[sizeof(unchanged)];memcpy(before,unchanged,sizeof(before));count=77;
    check(p::physics_query_overlap(w,v,unchanged,1,&count).status==p::PhysicsStatus::query_capacity&&count==77&&!memcmp(before,unchanged,sizeof(before))&&!p::physics_stats(w).faulted,"bounded overflow atomic");
    check(p::physics_query_overlap(w,v,nullptr,0,&count).status==p::PhysicsStatus::query_capacity&&count==77,"zero capacity actual hit");
    auto invalid=v;invalid.shape.dimensions.x=-1;
    check(p::physics_query_overlap(w,invalid,unchanged,2,&count).status==p::PhysicsStatus::invalid&&count==77,"invalid volume");
    invalid=v;invalid.sensors=p::SensorRayMode::only;
    check(p::physics_query_overlap(w,invalid,unchanged,2,&count).status==p::PhysicsStatus::ok&&!count,"sensor-only empty when no sensors");
    count=77;
    p::PhysicsHit3D untouched{wall,.8f,{}, {},true,false};
    auto invalid_cast=q;invalid_cast.rotation={0,0,0,0};
    check(p::physics_sweep(w,invalid_cast,&untouched).status==p::PhysicsStatus::invalid&&untouched.fraction==.8f,"invalid cast atomic");
    check(e::ecs_despawn(f.ecs,wall)==e::ECS_OK,"despawn before sync");
    check(p::physics_query_overlap(w,v,unchanged,2,&count).status==p::PhysicsStatus::stale&&count==77&&!memcmp(before,unchanged,sizeof(before)),"stale overlap atomic");
    check(p::physics_sweep(w,q,&untouched).status==p::PhysicsStatus::stale&&untouched.fraction==.8f,"stale cast atomic");
    check(p::physics_sweep(w,q,&untouched,wall).status==p::PhysicsStatus::stale,"stale ignored body");
    const auto reused=spawn(f,body(p::Motion3D::static_body),box({.1f,.5f,.5f}),{});
    check(reused.index==wall.index&&reused.generation!=wall.generation,"recycled generation");
    steps(w,1);check(cast(q).entity==reused&&volume(v)==2&&hits[0].entity==reused,"actual new body after sync");
    p::physics_destroy(w);cfg.max_query_hits=1;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"configured small scratch");steps(w,1);
    count=77;check(p::physics_query_overlap(w,v,unchanged,2,&count).status==p::PhysicsStatus::query_capacity&&count==77&&!memcmp(before,unchanged,sizeof(before)),"configured capacity atomic");
    check(volume(v,farther)==1&&hits[0].entity==reused,"retry after overflow");
    printf("Jolt query TOI: sphere %.5f, grazing %.5f, boxes %.5f/%.5f, capsules %.5f/%.5f\n",double(h.fraction),double(grazing.fraction),double(long_box.fraction),double(rotated.fraction),double(vertical.fraction),double(horizontal.fraction));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static void committed_queries(){
    auto a=fixture(),b=fixture();auto cfg=jolt_config(2);cfg.gravity={};cfg.max_query_hits=2;
    auto setup=[](Fixture &f){
        const auto ent=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-2,2,4});
        const p::Velocity3D v{{120,0,0},{}};
        check(e::ecs_set(f.ecs,ent,f.ids.velocity,&v)==e::ECS_OK,"moving native target");
        return ent;
    };
    const auto ea=setup(a),eb=setup(b);
    auto *wa=p::physics_create(a.ecs,a.scene,a.ids,cfg,p::jolt_backend());
    auto *wb=p::physics_create(b.ecs,b.scene,b.ids,cfg,p::jolt_backend());check(wa&&wb,"two native query worlds");
    const auto stats=p::physics_stats(wb);
    for(uint32_t i=0;i<8;++i){
        steps(wa,1);steps(wb,1);
        const auto pa=pose(a,ea),pb=pose(b,eb);const auto va=velocity(a,ea),vb=velocity(b,eb);
        check(pa.translation.x==pb.translation.x&&pa.translation.y==pb.translation.y&&pa.translation.z==pb.translation.z&&
              va.linear.x==vb.linear.x&&va.linear.y==vb.linear.y&&va.linear.z==vb.linear.z,"queries never alter native tick trajectory");
        const auto x=pb.translation.x;
        const p::Sweep3D q{sphere(.2f),{x,5,4},{x,-1,4},{0,0,0,1},1,1};
        p::PhysicsHit3D hit{};
        check(p::physics_sweep(wb,q,&hit).status==p::PhysicsStatus::ok&&hit.hit&&hit.entity==eb&&fabsf(hit.position.y-2.3f)<.01f,"committed moving target sweep");
        const p::OverlapQuery3D r{sphere(.1f),{pb.translation,{0,0,0,1}},1,1};
        p::PhysicsVolumeHit3D result[2]{};uint32_t count=0;
        check(p::physics_query_overlap(wb,r,result,2,&count).status==p::PhysicsStatus::ok&&count==1&&result[0].entity==eb&&
              ray(wb,q.from,q.to).entity==eb&&p::physics_stats(wb).core_allocated_bytes==stats.core_allocated_bytes,
              "native final pose shared by all query forms");
    }
    p::physics_destroy(wa);p::physics_destroy(wb);e::ecs_destroy(a.ecs);e::ecs_destroy(b.ecs);
}
int main(){
#if defined(VEINGINE_TEST_JOLT_MUTEX_FAULTS)
    runtime_failures();
#endif
    parallel_runtime();native_read_snapshot();collision();loads();exhaustion();staged_fault();queries();committed_queries();puts("Jolt independent ECS backend PASS");}
