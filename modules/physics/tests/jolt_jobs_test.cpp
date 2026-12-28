#include "test_fixture.hpp"
#include "../src/jolt_internal.hpp"
#include "veingine/jobs/async.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/atomic.hpp"
#include <Jolt/Core/Color.h>
namespace p=veingine::physics;
namespace j=veingine::jobs;
namespace t=veingine::threading;
using namespace veingine::physics::test;
namespace {
#define CHECK(x) check(bool(x),#x)
void pool_config(j::JobPool &pool,uint32_t workers=1,uint32_t capacity=1){
    CHECK(j::job_pool_open(&pool,{workers,capacity,1,1,0,capacity}).status==j::job_ok);
}
p::PhysicsConfig shared_config(uint32_t count,j::JobPool *pool){
    auto cfg=config(count);cfg.job_pool=pool;cfg.solver_resources={128,128,1024*1024};return cfg;
}
void pool_idle(j::JobPool &pool){
    j::JobAsyncScope scope{};
    CHECK(j::job_async_begin(&pool,&scope).status==j::job_ok);
    CHECK(j::job_async_end(&scope).status==j::job_ok);
}
void increment(t::AtomicWord32 &value){
    auto old=t::atomic_load_relaxed(value);
    while(!t::atomic_compare_exchange_relaxed(value,old,old+1)){}
}
void graph(j::JobPool &pool,uint32_t workers){
    const auto backend=p::jolt_backend();
    auto *opaque=backend.create(shared_config(1,&pool));CHECK(opaque);
    auto &ctx=*static_cast<p::jolt_detail::Context*>(opaque);
    auto &jobs=*ctx.jobs;CHECK(jobs.GetMaxConcurrency()==int(workers+1));
    const auto owner=t::current_thread();
    constexpr uint32_t rounds=100,fanout=64;
    t::AtomicWord32 parents{},children{},tails{},helper{},helper_child{},worker_creations{},batch_count{};
    for(uint32_t n=0;n<rounds;++n){
        CHECK(backend.begin_step(opaque)==p::PhysicsStatus::ok);
        CHECK(p::jolt_detail::claim_step(ctx)&&p::jolt_detail::start_jobs(ctx));
        {
            auto *barrier=jobs.CreateBarrier();CHECK(barrier);
            // No barrier help from owner until this specific independent
            // job completes: prove actual persistent helper participation.
            auto first=jobs.CreateJob("helper proof",JPH::Color::sRed,[&]{
                CHECK(!t::same_thread(owner,t::current_thread()));increment(helper);
                auto child=jobs.CreateJob("helper child",JPH::Color::sRed,[&]{increment(helper_child);},1);
                barrier->AddJob(child);child.RemoveDependency();
            });
            for(uint32_t i=0;!first.IsDone()&&i<1000000;++i)t::yield();
            CHECK(first.IsDone());
            auto tail=jobs.CreateJob("tail",JPH::Color::sBlue,[&]{increment(tails);},fanout);
            barrier->AddJob(tail);
            JPH::JobHandle batch[fanout];
            jobs.CreateJobs("batch",JPH::Color::sRed,[&]{increment(batch_count);},batch,fanout,1);
            barrier->AddJobs(batch,fanout);
            JPH::JobHandle::sRemoveDependencies(batch,fanout);
            for(uint32_t i=0;i<fanout;++i){
                auto parent=jobs.CreateJob("parent",JPH::Color::sBlue,[&,tail]{
                    increment(parents);
                    if(!t::same_thread(owner,t::current_thread()))increment(worker_creations);
                    auto child=jobs.CreateJob("child",JPH::Color::sRed,[&,tail]{increment(children);tail.RemoveDependency();},1);
                    barrier->AddJob(child);child.RemoveDependency();
                },1);
                barrier->AddJob(parent);parent.RemoveDependency();
            }
            jobs.WaitForJobs(barrier);jobs.DestroyBarrier(barrier);
        }
        backend.end_step(opaque);
        CHECK(t::atomic_load_relaxed(parents)==(n+1)*fanout&&t::atomic_load_relaxed(children)==(n+1)*fanout);
        CHECK(t::atomic_load_relaxed(tails)==n+1&&t::atomic_load_relaxed(helper)==n+1&&t::atomic_load_relaxed(helper_child)==n+1&&t::atomic_load_relaxed(batch_count)==(n+1)*fanout);
    }
    const auto created=t::atomic_load_relaxed(worker_creations)+rounds;
    printf("Jolt production dynamic graph %u helpers: %u parents/children/batch, %u tails, %u worker-created children\n",workers,rounds*fanout,rounds,created);
    pool_idle(pool);backend.destroy(opaque);
}
void admission(){
    CHECK(p::jolt_required_job_capacity(0)==0&&p::jolt_required_job_capacity(1)==1&&p::jolt_required_job_capacity(UINT32_MAX)==31);
    j::JobPool pool{};pool_config(pool);
    auto f=fixture();auto cfg=shared_config(4,&pool);cfg.gravity={};
    const auto backend=p::jolt_backend();CHECK(backend.capabilities&p::physics_shared_jobs);
    auto wrong=backend;wrong.begin_step=nullptr;CHECK(!p::physics_backend_valid(wrong));
    wrong=backend;wrong.end_step=nullptr;CHECK(!p::physics_backend_valid(wrong));
    wrong=backend;--wrong.version;CHECK(!p::physics_backend_valid(wrong));
    wrong=backend;wrong.capabilities&=~p::physics_shared_jobs;wrong.begin_step=nullptr;wrong.end_step=nullptr;
    CHECK(p::physics_backend_valid(wrong)&&!p::physics_create(f.ecs,f.scene,f.ids,cfg,wrong));
#if defined(VEINGINE_PHYSICS_HAS_BULLET)
    CHECK(!p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend()));
#endif
    j::JobPool short_pool{};pool_config(short_pool,2,1);auto bad=cfg;bad.job_pool=&short_pool;
    CHECK(!p::physics_create(f.ecs,f.scene,f.ids,bad,backend)&&j::job_pool_close(&short_pool).status==j::job_ok);
    auto *world=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);CHECK(world);
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.4f),{0,2,0});
    p::Load3D load{};load.impulse.x=2;
    CHECK(e::ecs_add(f.ecs,ball,f.ids.load,&load)==e::ECS_OK);
    j::JobAsyncScope held{};CHECK(j::job_async_begin(&pool,&held).status==j::job_ok);
    CHECK(p::physics_step(world).status==p::PhysicsStatus::busy&&!p::physics_stats(world).bodies&&!p::physics_stats(world).faulted);
    CHECK(pose(f,ball).translation.x==0&&static_cast<const p::Load3D*>(e::ecs_get_const(f.ecs,ball,f.ids.load))->impulse.x==2);
    CHECK(j::job_async_end(&held).status==j::job_ok);steps(world,1);
    CHECK(p::physics_stats(world).bodies==1&&fabsf(velocity(f,ball).linear.x-1)<.0001f&&pose(f,ball).translation.x>0);
    CHECK(static_cast<const p::Load3D*>(e::ecs_get_const(f.ecs,ball,f.ids.load))->impulse.x==0);
    const auto old=pose(f,ball);
    CHECK(j::job_pool_close(&pool).status==j::job_ok);pool_config(pool,0,1);
    CHECK(p::physics_step(world).status==p::PhysicsStatus::invalid&&!p::physics_stats(world).faulted&&pose(f,ball).translation.x==old.translation.x);
    CHECK(j::job_pool_close(&pool).status==j::job_ok);pool_config(pool);
    auto other=fixture();auto *second=p::physics_create(other.ecs,other.scene,other.ids,cfg,backend);CHECK(second);
    auto other_ball=spawn(other,body(p::Motion3D::dynamic_body),sphere(.4f),{0,3,0});
    auto invalid=load;invalid.force.x=cfg.limits.max_force+1;
    CHECK(e::ecs_set(f.ecs,ball,f.ids.load,&invalid)==e::ECS_OK);
    CHECK(p::physics_step(world).status==p::PhysicsStatus::invalid_load&&!p::physics_stats(world).faulted);
    steps(second,1);CHECK(pose(other,other_ball).translation.y==3);
    load={};CHECK(e::ecs_set(f.ecs,ball,f.ids.load,&load)==e::ECS_OK);steps(world,1);
    CHECK(fabsf(velocity(f,ball).linear.x-1)<.0001f);pool_idle(pool);
    CHECK(p::physics_destroy(second)==p::PhysicsStatus::ok&&p::physics_destroy(world)==p::PhysicsStatus::ok);
    e::ecs_destroy(other.ecs);e::ecs_destroy(f.ecs);
    CHECK(j::job_pool_close(&pool).status==j::job_ok);
    puts("Jolt shared admission: exact ABI, capability, capacity, busy/no mutation, preflight, reopen, two worlds PASS");
}
bool fail_insert(void *ctx,uint32_t slot,const p::RigidBody3D &b,const p::Collider3D &c,const p::BodyState3D &state,bool sensor){
    return slot==0&&p::jolt_backend().add(ctx,slot,b,c,state,sensor);
}
void staged_failure(j::JobPool &pool){
    auto f=fixture();auto cfg=shared_config(2,&pool);
    auto backend=p::jolt_backend();backend.add=fail_insert;
    const auto first=spawn(f,body(p::Motion3D::dynamic_body),sphere(.4f),{0,2,0});
    spawn(f,body(p::Motion3D::dynamic_body),sphere(.4f),{2,2,0});
    p::Load3D load{};load.impulse.y=1;CHECK(e::ecs_add(f.ecs,first,f.ids.load,&load)==e::ECS_OK);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);CHECK(w);
    CHECK(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&
        pose(f,first).translation.y==2&&velocity(f,first).linear.y==0&&
        static_cast<const p::Load3D*>(e::ecs_get_const(f.ecs,first,f.ids.load))->impulse.y==1);
    pool_idle(pool);CHECK(p::physics_destroy(w)==p::PhysicsStatus::ok);e::ecs_destroy(f.ecs);
    puts("Jolt shared failure before native Update: reservation released without launching helpers PASS");
}
void native_exhaustion(j::JobPool &pool){
    constexpr uint32_t count=32;
    auto f=fixture();auto cfg=shared_config(count,&pool);
    cfg.solver_resources.max_body_pairs=4;cfg.solver_resources.max_contact_constraints=4;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());CHECK(w);
    e::EcsEntity first{};
    for(uint32_t i=0;i<count;++i){
        const auto ent=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{float(i%4)*.1f,2+float(i/4)*.01f,0});
        if(!i)first=ent;
    }
    const auto old=pose(f,first);p::Load3D load{};load.impulse.y=1;
    CHECK(e::ecs_add(f.ecs,first,f.ids.load,&load)==e::ECS_OK);
    CHECK(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&
        pose(f,first).translation.y==old.translation.y&&velocity(f,first).linear.y==0&&
        static_cast<const p::Load3D*>(e::ecs_get_const(f.ecs,first,f.ids.load))->impulse.y==1);
    pool_idle(pool);CHECK(p::physics_step(w).status==p::PhysicsStatus::faulted);
    CHECK(p::physics_destroy(w)==p::PhysicsStatus::ok);e::ecs_destroy(f.ecs);
    puts("Jolt shared actual native Update capacity failure: pool released, ECS/load untouched PASS");
}
bool count_event(void *opaque,const p::PhysicsContactEvent3D &event){
    auto *counts=static_cast<uint32_t*>(opaque);++counts[uint32_t(event.phase)];return true;
}
void native_features(j::JobPool &pool){
    auto f=fixture();auto cfg=shared_config(6,&pool);cfg.gravity={};cfg.max_overlap_pairs=4;cfg.max_query_hits=6;
    cfg.max_constraints=1;cfg.max_constraint_anchor=8;cfg.linear_cast={.75f,.25f};
    const auto wall=spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{0,0,0});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
    CHECK(e::ecs_add(f.ecs,mover,f.ids.ccd_linear_cast,nullptr)==e::ECS_OK);
    const p::Velocity3D fast{{120,0,0},{}};CHECK(e::ecs_set(f.ecs,mover,f.ids.velocity,&fast)==e::ECS_OK);
    const auto zone=spawn(f,body(p::Motion3D::static_body,2,2),sphere(.5f),{5,0,0});
    CHECK(e::ecs_add(f.ecs,zone,f.ids.sensor,nullptr)==e::ECS_OK);
    const auto passing=spawn(f,body(p::Motion3D::dynamic_body,2,2),sphere(.3f),{4.4f,0,0});
    const auto anchor=spawn(f,body(p::Motion3D::static_body,4,4),sphere(.2f),{0,4,0});
    const auto jointed=spawn(f,body(p::Motion3D::dynamic_body,4,4),sphere(.3f),{2,4,0});
    e::EcsEntity joint{};CHECK(e::ecs_spawn(f.ecs,{&f.ids.constraint,1},&joint)==e::ECS_OK);
    p::Constraint3D params{};params.kind=p::ConstraintKind3D::fixed;params.anchor_a={2,0,0};
    const p::ConstraintBodies3D endpoints{anchor,jointed};
    CHECK(e::ecs_set(f.ecs,joint,f.ids.constraint,&params)==e::ECS_OK&&e::ecs_set(f.ecs,joint,f.ids.constraint_bodies,&endpoints)==e::ECS_OK);
    p::Load3D impulse{};impulse.impulse.y=4;CHECK(e::ecs_add(f.ecs,jointed,f.ids.load,&impulse)==e::ECS_OK);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());CHECK(w);
    steps(w,1);
    CHECK(pose(f,mover).translation.x<-.1f&&fabsf(velocity(f,mover).linear.x)<1&&p::physics_stats(w).ccd_bodies==1);
    CHECK(p::physics_stats(w).constraints==1&&fabsf(pose(f,jointed).translation.y-4)<.02f);
    CHECK(p::physics_stats(w).overlap_pairs==1);
    uint32_t events[3]{};CHECK(p::physics_visit_overlap_events(w,count_event,events).status==p::PhysicsStatus::ok&&events[uint32_t(p::ContactPhase::begin)]==1);
    p::PhysicsVolumeHit3D hits[6]{};uint32_t count{};
    const p::OverlapQuery3D query{sphere(.1f),{{5,0,0},{0,0,0,1}},2,2,p::SensorRayMode::only};
    CHECK(p::physics_query_overlap(w,query,hits,6,&count).status==p::PhysicsStatus::ok&&count==1&&hits[0].entity==zone);
    const auto rayhit=ray(w,{1,0,0},{-1,0,0});CHECK(rayhit.hit&&rayhit.entity==wall);
    auto moved=pose(f,passing);moved.translation.x=7;
    CHECK(e::ecs_set(f.ecs,passing,f.scene.local,&moved)==e::ECS_OK);
    steps(w,1);CHECK(!p::physics_stats(w).overlap_pairs);
    memset(events,0,sizeof(events));CHECK(p::physics_visit_overlap_events(w,count_event,events).status==p::PhysicsStatus::ok&&events[uint32_t(p::ContactPhase::end)]==1);
    steps(w,10);pool_idle(pool);
    CHECK(p::physics_destroy(w)==p::PhysicsStatus::ok);e::ecs_destroy(f.ecs);
    puts("Jolt shared real ECS: CCD, fixed joint/impulse, sensor begin/end, volume and ray PASS");
}
}
int main(){
    admission();
    for(uint32_t workers=1;workers<=2;++workers){
        j::JobPool pool{};pool_config(pool,workers,workers);
        graph(pool,workers);native_features(pool);staged_failure(pool);native_exhaustion(pool);
        CHECK(j::job_pool_close(&pool).status==j::job_ok);
    }
}
