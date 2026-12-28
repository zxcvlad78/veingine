#include "test_fixture.hpp"
#include "../src/jolt_internal.hpp"
#include "veingine/jobs/async.hpp"
#include "veingine/threading/thread.hpp"
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
#include <errno.h>
#include <pthread.h>
namespace {
// Only the owner test thread observes the actual pool mutex. Worker
// threads have independent zero-initialized TLS; no shared counter races.
struct LockProbe {pthread_mutex_t *target{};uint32_t count{},fail_at{};bool capture{};};
thread_local LockProbe probe{};
}
extern "C" int __real_pthread_mutex_lock(pthread_mutex_t *);
extern "C" int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex){
    if(probe.capture&&!probe.target)probe.target=mutex;
    if(mutex==probe.target&&++probe.count==probe.fail_at)return EIO;
    return __real_pthread_mutex_lock(mutex);
}
#endif
namespace p=veingine::physics;
namespace j=veingine::jobs;
using namespace veingine::physics::test;
namespace {
#define CHECK(x) check(bool(x),#x)
constexpr float seconds=1.f/60.f;
void pool_config(j::JobPool &pool,uint32_t workers){
    CHECK(j::job_pool_open(&pool,{workers,workers,1,1,0,workers}).status==j::job_ok);
}
void pool_idle(j::JobPool &pool){
    j::JobAsyncScope scope{};CHECK(j::job_async_begin(&pool,&scope).status==j::job_ok);
    CHECK(j::job_async_end(&scope).status==j::job_ok);
}
p::PhysicsConfig shared_config(uint32_t count,j::JobPool &pool){
    auto cfg=config(count);cfg.job_pool=&pool;cfg.solver_resources={512,512,1024*1024};return cfg;
}
void observe_pool(j::JobPool &pool){
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
    probe={};probe.capture=true;pool_idle(pool);probe.capture=false;
    CHECK(probe.target&&probe.count==2);
#else
    pool_idle(pool);
#endif
}
void reset_probe(){
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
    probe.count=0;probe.fail_at=0;
#endif
}
void owner_locks(uint32_t expected,uint32_t extra=0){
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
    if(probe.count<expected||probe.count>expected+extra)
        fprintf(stderr,"Pool owner locks actual=%u expected=%u..%u\n",probe.count,expected,expected+extra);
    CHECK(probe.count>=expected&&probe.count<=expected+extra);
#else
    (void)expected;(void)extra;
#endif
}
uint32_t active(const p::jolt_detail::Context &c){
    return c.system.GetNumActiveBodies(JPH::EBodyType::RigidBody);
}
bool equal(s::Vec3 a,s::Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
bool equal(const p::BodyState3D &a,const p::BodyState3D &b){
    const auto &x=a.pose.rotation,&y=b.pose.rotation;
    return equal(a.pose.translation,b.pose.translation)&&x.x==y.x&&x.y==y.y&&x.z==y.z&&x.w==y.w&&
        equal(a.velocity.linear,b.velocity.linear)&&equal(a.velocity.angular,b.velocity.angular);
}
void begin(const p::Backend3D &backend,void *opaque){
    reset_probe();CHECK(backend.begin_step(opaque)==p::PhysicsStatus::ok);
    // Reservation itself is one pool lock; no helpers are submitted yet.
    owner_locks(1);
}
void finish(const p::Backend3D &backend,void *opaque,uint32_t workers){
    CHECK(backend.step(opaque,seconds));
    // Each admitted helper has one submission and finish. The owner may
    // additionally execute its queued stop-only task during join, which
    // re-locks the JobPool once. Idle has no such range or extra locks.
    owner_locks(1+2*workers,workers);
    CHECK(!backend.step(opaque,seconds)); // one native update per reservation
    owner_locks(1+2*workers,workers);
    backend.end_step(opaque);owner_locks(2+2*workers,workers);
}
uint32_t settle(const p::Backend3D &backend,p::jolt_detail::Context &c,uint32_t workers){
    uint32_t ticks{};
    while(active(c)&&ticks<600){begin(backend,&c);finish(backend,&c,workers);++ticks;}
    CHECK(!active(c));return ticks;
}
void ideal_idle(uint32_t workers){
    j::JobPool pool{};pool_config(pool,workers);observe_pool(pool);
    const auto backend=p::jolt_backend();constexpr uint32_t count=64;
    void *opaque=backend.create(shared_config(count+1,pool));CHECK(opaque);
    auto &c=*static_cast<p::jolt_detail::Context*>(opaque);
    // Empty and static-only worlds do maintenance without helper dispatch.
    CHECK(!backend.step(opaque,seconds));begin(backend,opaque);finish(backend,opaque,0);
    begin(backend,opaque);
    const auto ground=body(p::Motion3D::static_body);
    CHECK(backend.add(opaque,0,ground,box({10,.5f,10}),{{{0,-.5f,0},{0,0,0,1}},{}},false));
    finish(backend,opaque,0);
    begin(backend,opaque);
    // Native dynamic additions are still staged, not active, at admission.
    for(uint32_t n=0;n<count;++n)CHECK(backend.add(opaque,n+1,body(p::Motion3D::dynamic_body),sphere(.4f),
        {{{float(n%8)*1.5f-6,4,float(n/8)*1.5f-6},{0,0,0,1}},{}},false));
    CHECK(!active(c));finish(backend,opaque,workers);CHECK(active(c));
    const auto ticks=settle(backend,c,workers)+1;
    p::BodyState3D old[count]{};
    for(uint32_t i=0;i<count;++i)CHECK(backend.read(opaque,i+1,&old[i]));
    constexpr uint32_t idle_ticks=1000;
    for(uint32_t i=0;i<idle_ticks;++i){begin(backend,opaque);finish(backend,opaque,0);CHECK(!active(c));}
    for(uint32_t i=0;i<count;++i){p::BodyState3D state{};CHECK(backend.read(opaque,i+1,&state)&&equal(old[i],state));}
    // Observe the real wake events after reservation, before Update.
    begin(backend,opaque);p::Load3D load{};load.impulse.y=4;
    CHECK(backend.apply_load(opaque,1,load)&&active(c));finish(backend,opaque,workers);
    p::BodyState3D awake{};CHECK(backend.read(opaque,1,&awake)&&awake.pose.translation.y>old[0].pose.translation.y);
    settle(backend,c,workers);
    begin(backend,opaque);p::BodyState3D moved{};CHECK(backend.read(opaque,1,&moved));
    moved.pose.translation.y+=1;moved.velocity={};
    CHECK(backend.write(opaque,1,moved)&&active(c));finish(backend,opaque,workers);
    CHECK(backend.read(opaque,1,&awake)&&awake.pose.translation.y<moved.pose.translation.y);
    settle(backend,c,workers);
    begin(backend,opaque);backend.remove(opaque,0);CHECK(active(c));
    finish(backend,opaque,workers);
    CHECK(backend.read(opaque,1,&awake)&&awake.velocity.linear.y<0);
    backend.destroy(opaque);pool_idle(pool);
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
    printf("Jolt idle exact: %u helpers, %u bodies slept in %u ticks, %u idle Updates without dispatch, load/teleport/remove wake PASS\n",
        workers,count,ticks,idle_ticks);
#else
    printf("Jolt idle exact states: %u helpers, %u bodies slept in %u ticks, %u idle Updates, load/teleport/remove wake PASS\n",
        workers,count,ticks,idle_ticks);
#endif
    CHECK(j::job_pool_close(&pool).status==j::job_ok);
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
    probe={};
#endif
}
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
void late_admission_failure(uint32_t fail_at){
    j::JobPool pool{};pool_config(pool,2);observe_pool(pool);
    auto f=fixture();const auto actor=spawn(f,body(p::Motion3D::dynamic_body),sphere(.4f),{0,2,0});
    p::Load3D load{};load.impulse.y=1;CHECK(e::ecs_add(f.ecs,actor,f.ids.load,&load)==e::ECS_OK);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,shared_config(1,pool),p::jolt_backend());CHECK(w);
    reset_probe();probe.fail_at=fail_at;
    // The target is the actual owner JobPool lock from a known begin/end.
    // 1=reservation, 2/3=first/second helper submission. Fail once, after
    // body staging/load synchronization. Partial tickets must be drained.
    CHECK(p::physics_step(w).status==p::PhysicsStatus::backend_failed);
    CHECK(probe.count>=fail_at&&p::physics_stats(w).faulted&&pose(f,actor).translation.y==2&&
        velocity(f,actor).linear.y==0&&static_cast<const p::Load3D*>(e::ecs_get_const(f.ecs,actor,f.ids.load))->impulse.y==1);
    pool_idle(pool);CHECK(p::physics_step(w).status==p::PhysicsStatus::faulted);
    CHECK(p::physics_destroy(w)==p::PhysicsStatus::ok);e::ecs_destroy(f.ecs);
    CHECK(j::job_pool_close(&pool).status==j::job_ok);probe={};
    printf("Jolt late admission failure at helper %u: pending ECS load untouched and reservation released PASS\n",fail_at-1);
}
#endif
}
int main(){
    ideal_idle(1);ideal_idle(2);
#if defined(VEINGINE_TEST_JOLT_IDLE_JOB_LOCKS)
    late_admission_failure(2);late_admission_failure(3);
#endif
}
