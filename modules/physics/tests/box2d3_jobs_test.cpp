#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "veingine/jobs/async.hpp"
#include <time.h>
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace j=veingine::jobs;
using namespace veingine::physics::test;
namespace {
#define CHECK(x) check(bool(x),#x)
void pool_config(j::JobPool &pool,uint32_t workers=1,uint32_t capacity=4){
    CHECK(j::job_pool_open(&pool,{workers,capacity,1,1,0,capacity}).status==j::job_ok);
}
void control(){
    CHECK(p::box2d3_required_job_capacity(0)==0);
    CHECK(p::box2d3_required_job_capacity(1)==4);
    CHECK(p::box2d3_required_job_capacity(63)==66);
    CHECK(p::box2d3_required_job_capacity(64)==0);
    CHECK(p::box2d3_required_job_capacity(UINT32_MAX)==0);
    j::JobPool pool{};pool_config(pool);
    auto f=fixture();auto cfg=config2_v3(4);cfg.gravity={};cfg.job_pool=&pool;
    auto backend=p::box2d3_backend();CHECK(backend.capabilities&p::physics2d_shared_jobs);
    auto invalid=backend;invalid.begin_step=nullptr;CHECK(!p::physics2d_backend_valid(invalid));
    invalid=backend;invalid.capabilities&=~p::physics2d_shared_jobs;invalid.begin_step=nullptr;invalid.end_step=nullptr;
    CHECK(p::physics2d_backend_valid(invalid)&&!p::physics2d_create(f.ecs,f.scene,f.ids,cfg,invalid));
    j::JobPool short_pool{};pool_config(short_pool,1,3);auto bad=cfg;bad.job_pool=&short_pool;
    CHECK(!p::physics2d_create(f.ecs,f.scene,f.ids,bad,backend)&&j::job_pool_close(&short_pool).status==j::job_ok);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);CHECK(w);
    auto actor=spawn2(f,body(p::Motion2D::dynamic_body),circle(.4f),{0,2});p::Load2D impulse{};impulse.impulse.x=2;
    CHECK(e::ecs_add(f.ecs,actor,f.ids.load2d,&impulse)==e::ECS_OK);
    j::JobAsyncScope hold{};CHECK(j::job_async_begin(&pool,&hold).status==j::job_ok);
    CHECK(p::physics2d_step(w).status==p::PhysicsStatus::busy&&!p::physics2d_stats(w).bodies&&!p::physics2d_stats(w).faulted);
    CHECK(pose(f,actor).translation.x==0&&static_cast<const p::Load2D*>(e::ecs_get_const(f.ecs,actor,f.ids.load2d))->impulse.x==2);
    CHECK(j::job_async_end(&hold).status==j::job_ok);steps2(w,1);
    CHECK(p::physics2d_stats(w).bodies==1&&fabsf(velocity2(f,actor).linear.x-1)<.0001f&&pose(f,actor).translation.x>0);
    CHECK(static_cast<const p::Load2D*>(e::ecs_get_const(f.ecs,actor,f.ids.load2d))->impulse.x==0);
    // Idle pool wrapper can be reopened, but mismatching native workers or
    // budget must reject before any ECS/native state changes.
    const auto old=pose(f,actor);CHECK(j::job_pool_close(&pool).status==j::job_ok);pool_config(pool,0,4);
    CHECK(p::physics2d_step(w).status==p::PhysicsStatus::invalid&&!p::physics2d_stats(w).faulted&&pose(f,actor).translation.x==old.translation.x);
    CHECK(j::job_pool_close(&pool).status==j::job_ok);pool_config(pool);
    auto other=fixture();auto *w2=p::physics2d_create(other.ecs,other.scene,other.ids,cfg,backend);CHECK(w2);
    auto ball=spawn2(other,body(p::Motion2D::dynamic_body),circle(.4f),{0,3});
    // Invalid authored load preflight also releases pool reservation.
    auto illegal=impulse;illegal.force.x=cfg.limits.max_force+1;CHECK(e::ecs_set(f.ecs,actor,f.ids.load2d,&illegal)==e::ECS_OK);
    CHECK(p::physics2d_step(w).status==p::PhysicsStatus::invalid_load&&!p::physics2d_stats(w).faulted);
    steps2(w2,1);CHECK(pose(other,ball).translation.y==3);
    impulse={};CHECK(e::ecs_set(f.ecs,actor,f.ids.load2d,&impulse)==e::ECS_OK);steps2(w,1);CHECK(fabsf(velocity2(f,actor).linear.x-1)<.0001f);
    CHECK(p::physics2d_destroy(w2)==p::PhysicsStatus::ok&&p::physics2d_destroy(w)==p::PhysicsStatus::ok&&j::job_pool_close(&pool).status==j::job_ok);
    e::ecs_destroy(other.ecs);e::ecs_destroy(f.ecs);
    puts("Box2D3 shared jobs: capability, budget, busy before native mutation/load, invalid preflight, reopen and two worlds PASS");
}
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;}
uint64_t mix(uint64_t h,uint32_t v){return (h^v)*UINT64_C(1099511628211);}
uint64_t floating(uint64_t h,float f){uint32_t bits{};memcpy(&bits,&f,sizeof(bits));return mix(h,bits);}
struct EventTrace {uint64_t hash;uint64_t begins,persists,ends;};
bool event(void *user,const p::PhysicsContactEvent2D &ev){auto &out=*static_cast<EventTrace*>(user);out.hash=mix(out.hash,ev.a.index);out.hash=mix(out.hash,ev.a.generation);out.hash=mix(out.hash,ev.b.index);out.hash=mix(out.hash,ev.b.generation);out.hash=mix(out.hash,uint32_t(ev.phase));
    switch(ev.phase){case p::ContactPhase::begin:++out.begins;break;case p::ContactPhase::persist:++out.persists;break;case p::ContactPhase::end:++out.ends;break;}return true;}
int cmp(const void *a,const void *b){const auto x=*static_cast<const uint64_t*>(a),y=*static_cast<const uint64_t*>(b);return (x>y)-(x<y);}
struct Result {double first,p50,p95;EventTrace events;uint64_t pairs;size_t bytes;};
Result scenario(uint32_t count,uint32_t ticks,bool parallel,uint64_t *trace){
    auto f=fixture(count+1);auto cfg=config2_v3(count+1);cfg.max_contact_pairs=count*3;
    constexpr uint32_t rows=4;constexpr float spacing=1.1f;
    const uint32_t columns=(count+rows-1)/rows;
    const float extent=float(columns)*spacing*.5f+2.f;
    cfg.limits.max_extent=fmaxf(cfg.limits.max_extent,extent);
    cfg.limits.max_position=fmaxf(cfg.limits.max_position,extent+10.f);
    j::JobPool jobs{};if(parallel){pool_config(jobs);cfg.job_pool=&jobs;}
    auto *ids=static_cast<e::EcsEntity*>(malloc(size_t(count)*sizeof(e::EcsEntity)));auto *samples=static_cast<uint64_t*>(malloc(size_t(ticks)*sizeof(uint64_t)));CHECK(ids&&samples);
    spawn2(f,body(p::Motion2D::static_body),rectangle({extent,.5f}),{0,-.5f});
    const p::Load2D zero{};
    for(uint32_t i=0;i<count;++i){ids[i]=spawn2(f,body(p::Motion2D::dynamic_body),circle(.47f),{(float(i/rows)-float(columns-1)*.5f)*spacing,1.f+float(i%rows)*spacing});CHECK(e::ecs_add(f.ecs,ids[i],f.ids.load2d,&zero)==e::ECS_OK);}
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());CHECK(w);
    EventTrace totals{UINT64_C(1469598103934665603),0,0,0};uint64_t pairs=0;
    for(uint32_t tick=0;tick<ticks;++tick){
        // Authored periodic loads keep the physical workload awake without
        // modifying the SDK settings or skipping bodies. Input outside timer.
        if(tick%30==0)for(uint32_t i=0;i<count;++i){p::Load2D input{};input.impulse={i%2?.02f:-.02f,.06f};CHECK(e::ecs_set(f.ecs,ids[i],f.ids.load2d,&input)==e::ECS_OK);}
        const auto start=clock_ns();steps2(w,1);samples[tick]=clock_ns()-start;
        const auto stats=p::physics2d_stats(w);CHECK(stats.bodies==count+1&&!stats.faulted&&stats.contact_step==tick+1);
        pairs+=stats.contact_pairs;EventTrace events{mix(UINT64_C(1469598103934665603),stats.contact_pairs),0,0,0};
        CHECK(p::physics2d_visit_contact_events(w,event,&events).status==p::PhysicsStatus::ok);
        totals.begins+=events.begins;totals.persists+=events.persists;totals.ends+=events.ends;
        uint64_t h=events.hash;for(uint32_t i=0;i<count;++i){const auto t=pose(f,ids[i]);const auto v=velocity2(f,ids[i]);h=floating(h,t.translation.x);h=floating(h,t.translation.y);h=floating(h,t.translation.z);h=floating(h,t.rotation.z);h=floating(h,t.rotation.w);h=floating(h,v.linear.x);h=floating(h,v.linear.y);h=floating(h,v.angular);CHECK(t.translation.z==7);const auto *load=static_cast<const p::Load2D*>(e::ecs_get_const(f.ecs,ids[i],f.ids.load2d));CHECK(load&&!load->impulse.x&&!load->impulse.y);}
        trace[tick]=h;totals.hash=(totals.hash^h)*UINT64_C(1099511628211);
    }
    CHECK(totals.begins&&pairs);const double first=double(samples[0])/1e6;
    qsort(samples,ticks,sizeof(uint64_t),cmp);const auto stats=p::physics2d_stats(w);
    Result out{first,double(samples[ticks/2])/1e6,double(samples[(ticks*95+99)/100-1])/1e6,totals,pairs,stats.core_allocated_bytes};
    CHECK(p::physics2d_destroy(w)==p::PhysicsStatus::ok);if(parallel)CHECK(j::job_pool_close(&jobs).status==j::job_ok);
    e::ecs_destroy(f.ecs);free(samples);free(ids);return out;
}
void compare(uint32_t count,uint32_t ticks,bool reverse){
    auto *a=static_cast<uint64_t*>(malloc(size_t(ticks)*sizeof(uint64_t))),*b=static_cast<uint64_t*>(malloc(size_t(ticks)*sizeof(uint64_t)));CHECK(a&&b);
    Result serial{},parallel{};if(reverse){parallel=scenario(count,ticks,true,b);serial=scenario(count,ticks,false,a);}else{serial=scenario(count,ticks,false,a);parallel=scenario(count,ticks,true,b);}
    uint32_t different=0;for(uint32_t i=0;i<ticks;++i)different+=a[i]!=b[i];
    printf("%s actual ECS Box2D3 %u bodies/%u ticks: single first/p50/p95 %.3f/%.3f/%.3fms, two %.3f/%.3f/%.3fms, digest %016llx/%016llx, differing %u, begin/persist/end %llu/%llu/%llu vs %llu/%llu/%llu, pair sum %llu/%llu, core bytes %zu/%zu\n",reverse?"BA":"AB",count,ticks,serial.first,serial.p50,serial.p95,parallel.first,parallel.p50,parallel.p95,(unsigned long long)serial.events.hash,(unsigned long long)parallel.events.hash,different,(unsigned long long)serial.events.begins,(unsigned long long)serial.events.persists,(unsigned long long)serial.events.ends,(unsigned long long)parallel.events.begins,(unsigned long long)parallel.events.persists,(unsigned long long)parallel.events.ends,(unsigned long long)serial.pairs,(unsigned long long)parallel.pairs,serial.bytes,parallel.bytes);
    CHECK(!different&&serial.events.begins==parallel.events.begins&&serial.events.persists==parallel.events.persists&&serial.events.ends==parallel.events.ends&&serial.pairs==parallel.pairs&&serial.bytes==parallel.bytes);free(a);free(b);
}
}
int main(int argc,char **argv){if(argc==1){control();compare(256,120,false);}else{CHECK(argc==3||argc==4);const auto count=uint32_t(strtoul(argv[1],nullptr,10)),ticks=uint32_t(strtoul(argv[2],nullptr,10));CHECK(count&&count<=100000&&ticks>=120&&ticks<=600);const bool rev=argc==4&&!strcmp(argv[3],"--reverse");CHECK(argc==3||rev);compare(count,ticks,rev);}}
