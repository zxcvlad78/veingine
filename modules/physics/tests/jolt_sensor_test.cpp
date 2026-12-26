#include "test_fixture.hpp"
#include "veingine/physics/jolt.hpp"
namespace p=veingine::physics;
using namespace veingine::physics::test;
namespace {
p::PhysicsConfig sensor_config(uint32_t capacity,uint32_t pairs){
    auto c=config(capacity);c.gravity={};c.max_overlap_pairs=pairs;c.max_query_hits=capacity;
    c.solver_resources={128,128,1024*1024};return c;
}
void sensor(Fixture &f,e::EcsEntity ent){check(e::ecs_add(f.ecs,ent,f.ids.sensor,nullptr)==e::ECS_OK,"actual sparse sensor");}
void position(Fixture &f,e::EcsEntity ent,s::Vec3 at,s::Vec3 speed={}){
    auto t=pose(f,ent);t.translation=at;const p::Velocity3D v{speed,{}};
    check(e::ecs_set(f.ecs,ent,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.velocity,&v)==e::ECS_OK,"author pose/velocity");
}
struct Events {uint32_t count{},begin{},persist{},end{};p::PhysicsContactEvent3D rows[8]{};};
bool event(void *opaque,const p::PhysicsContactEvent3D &v){
    auto &ev=*static_cast<Events *>(opaque);check(ev.count<8,"event bound");
    ev.rows[ev.count++]=v;switch(v.phase){case p::ContactPhase::begin:++ev.begin;break;case p::ContactPhase::persist:++ev.persist;break;case p::ContactPhase::end:++ev.end;break;}
    return true;
}
Events history(p::PhysicsWorld *w){Events ev{};check(p::physics_visit_overlap_events(w,event,&ev).status==p::PhysicsStatus::ok,"actual history");return ev;}
struct Pairs {p::PhysicsOverlap rows[8]{};uint32_t count{};bool stop{};};
bool pair(void *opaque,const p::PhysicsOverlap &v){
    auto &o=*static_cast<Pairs *>(opaque);check(o.count<8&&v.a.index<v.b.index&&(v.sensor_a||v.sensor_b),"canonical sensor roots");
    o.rows[o.count++]=v;return !o.stop;
}
Pairs raw(p::PhysicsWorld *w){Pairs o{};check(p::physics_visit_overlaps(w,pair,&o).status==p::PhysicsStatus::ok,"actual native overlaps");return o;}
bool contains(const Pairs &o,e::EcsEntity a,e::EcsEntity b){
    for(uint32_t i=0;i<o.count;++i)if((o.rows[i].a==a&&o.rows[i].b==b)||(o.rows[i].a==b&&o.rows[i].b==a))return true;
    return false;
}
void passthrough(){
    auto f=fixture();auto cfg=sensor_config(8,8);
    const uint32_t high=0x80000000u;
    const auto zone=spawn(f,body(p::Motion3D::static_body,high,high),box({.5f,1,1}),{});sensor(f,zone);
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body,high,high),sphere(.25f),{-1.05f,0,0});position(f,mover,{-1.05f,0,0},{30,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"Jolt native sensor world");
    check(!history(w).count&&!raw(w).count,"no pre-step snapshot");
    steps(w,1);check(history(w).begin==1&&contains(raw(w),zone,mover)&&fabsf(pose(f,mover).translation.x+.55f)<.002f,"same first final-pose entry");
    p::PhysicsHit3D hit{};
    p::Ray3D rayq{{.4f,3,0},{.4f,-3,0},high,high};
    check(p::physics_raycast(w,rayq,&hit).status==p::PhysicsStatus::ok&&!hit.hit,"ray excludes sensor");
    const p::SensorRayMode modes[]{p::SensorRayMode::only,p::SensorRayMode::include};
    for(auto mode:modes){
        rayq.sensors=mode;
        check(p::physics_raycast(w,rayq,&hit).status==p::PhysicsStatus::ok&&hit.hit&&hit.sensor&&hit.entity==zone,"sensor ray");
        const p::Sweep3D cast{sphere(.1f),rayq.from,rayq.to,{0,0,0,1},high,high,mode};
        check(p::physics_sweep(w,cast,&hit).status==p::PhysicsStatus::ok&&hit.hit&&hit.sensor&&hit.entity==zone&&fabsf(hit.position.y-1)<.01f,"sensor native sweep");
        check(p::physics_sweep(w,cast,&hit,zone).status==p::PhysicsStatus::ok&&!hit.hit,"ignored sensor sweep");
    }
    const p::OverlapQuery3D v{sphere(.1f),{{.4f,.5f,0},{0,0,0,1}},high,high,p::SensorRayMode::only};
    p::PhysicsVolumeHit3D volumes[2]{};uint32_t count=0;
    check(p::physics_query_overlap(w,v,volumes,2,&count).status==p::PhysicsStatus::ok&&count==1&&volumes[0].entity==zone&&volumes[0].sensor,"sensor volume");
    steps(w,1);check(history(w).persist==1,"first persist");steps(w,1);check(history(w).persist==1,"second persist");
    steps(w,1);check(history(w).end==1&&!raw(w).count&&fabsf(velocity(f,mover).linear.x-30)<.001f&&fabsf(pose(f,mover).translation.x-.95f)<.002f,"pass through with no response");
    steps(w,1);check(!history(w).count,"End once");
    const auto kin=spawn(f,body(p::Motion3D::kinematic_body,high,high),sphere(.4f),{});
    const auto stat=spawn(f,body(p::Motion3D::static_body,high,high),sphere(.4f),{});
    steps(w,1);check(!raw(w).count&&e::ecs_alive(f.ecs,kin)&&e::ecs_alive(f.ecs,stat),"non-dynamic pair excluded by shared policy");
    position(f,mover,{});auto mask=body(p::Motion3D::dynamic_body,high,1);
    check(e::ecs_set(f.ecs,mover,f.ids.body,&mask)==e::ECS_OK,"bilateral filter edit");steps(w,1);
    check(!raw(w).count,"one-way mask not enough");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void lifecycle(){
    auto f=fixture();auto cfg=sensor_config(5,5);
    const auto zone=spawn(f,body(p::Motion3D::static_body),sphere(.5f),{});sensor(f,zone);
    auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{.8f,.8f,0});
    const auto third=spawn(f,body(p::Motion3D::dynamic_body),sphere(.25f),{5,0,0});sensor(f,third);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"native sphere sensors");steps(w,1);
    check(!raw(w).count,"overlapping AABB not enough");
    position(f,mover,{.85f,0,0});steps(w,1);check(history(w).begin==1,"real geometry");
    check(e::ecs_remove(f.ecs,zone,f.ids.sensor)==e::ECS_OK,"toggle off");steps(w,1);check(history(w).end==1&&pose(f,mover).translation.x>.85f,"actual solid response restored");
    sensor(f,zone);position(f,mover,{.85f,0,0});steps(w,1);check(history(w).begin==1,"toggle on");
    sensor(f,mover);steps(w,1);const auto o=raw(w);check(o.count==1&&o.rows[0].sensor_a&&o.rows[0].sensor_b,"both sensor ends once");
    Pairs stopped{};stopped.stop=true;check(p::physics_visit_overlaps(w,pair,&stopped).status==p::PhysicsStatus::ok&&stopped.count==1,"visitor early stop");
    auto old=mover;check(e::ecs_despawn(f.ecs,mover)==e::ECS_OK,"despawn old");
    Pairs stale{};check(p::physics_visit_overlaps(w,pair,&stale).status==p::PhysicsStatus::stale,"stale identity rejected");
    mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{.85f,0,0});sensor(f,mover);
    check(old.index==mover.index&&old.generation!=mover.generation,"recycled root");steps(w,1);
    check(history(w).begin==1&&history(w).end==1&&contains(raw(w),zone,mover),"old End and new Begin");
    check(e::ecs_despawn(f.ecs,zone)==e::ECS_OK,"remove earliest indexed sensor");steps(w,1);
    position(f,third,{.85f,0,0});steps(w,1);check(raw(w).count==1&&contains(raw(w),third,mover),"dense swap still resolves");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void raw_and_capacity(){
    auto f=fixture();auto cfg=sensor_config(3,0);
    const auto zone=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{-1.05f,0,0});sensor(f,zone);
    const auto other=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{1.05f,0,0});
    position(f,zone,{-1.05f,0,0},{36,0,0});position(f,other,{1.05f,0,0},{-36,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"raw only sensor");steps(w,1);
    check(raw(w).count==1&&contains(raw(w),zone,other)&&!p::physics_stats(w).overlap_capacity&&p::physics_visit_overlap_events(w,event,nullptr).status==p::PhysicsStatus::unsupported,"actual moving raw pair, history optional");
    check(fabsf(velocity(f,zone).linear.x-36)<.001f&&fabsf(velocity(f,other).linear.x+36)<.001f,"both retain velocities");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();cfg=sensor_config(3,1);
    const auto z=spawn(f,body(p::Motion3D::static_body),sphere(1),{});sensor(f,z);
    const auto a=spawn(f,body(p::Motion3D::dynamic_body),sphere(.2f),{.6f,0,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.2f),{-3,0,0});
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"bounded world");steps(w,1);
    const auto stats=p::physics_stats(w);check(stats.overlap_pairs==1&&stats.overlap_step==1&&e::ecs_alive(f.ecs,a),"committed pair");
    position(f,b,{-.6f,0,0});const p::Load3D load{{},{},{.1f,0,0},{}};
    check(e::ecs_add(f.ecs,b,f.ids.load,&load)==e::ECS_OK,"pending load");const auto before=pose(f,b);
    check(p::physics_step(w).status==p::PhysicsStatus::overlap_capacity,"real overlap budget exceeded");
    const auto failed=p::physics_stats(w);const auto *pending=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,b,f.ids.load));
    check(failed.faulted&&failed.overlap_step==stats.overlap_step&&failed.overlap_pairs==stats.overlap_pairs&&pose(f,b).translation.x==before.translation.x&&pending&&pending->impulse.x==.1f&&velocity(f,b).linear.x==0,"history transform velocity and pending load unchanged");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void sleeping_and_motion(){
    auto f=fixture();auto cfg=sensor_config(3,3);cfg.gravity={0,-9.81f,0};
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({4,.5f,4}),{0,-.5f,0});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,2,0});
    const auto zone=spawn(f,body(p::Motion3D::kinematic_body),sphere(.5f),{3,.5f,0});sensor(f,zone);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"sleep sensor world");steps(w,300);
    check(fabsf(pose(f,mover).translation.y-.5f)<.05f&&!raw(w).count,"resting actual support");
    position(f,zone,{.6f,.5f,0});steps(w,1);
    check(history(w).begin==1&&contains(raw(w),zone,mover)&&fabsf(velocity(f,mover).linear.x)<.001f&&e::ecs_alive(f.ecs,floor),"kinematic sensor moved into sleeping dynamic");
    position(f,zone,{3,.5f,0});steps(w,1);check(history(w).end==1&&!raw(w).count,"kinematic exit");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void discrete(){
    auto f=fixture();auto cfg=sensor_config(2,1);
    const auto zone=spawn(f,body(p::Motion3D::static_body),box({.1f,1,1}),{});sensor(f,zone);
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.1f),{-.6f,0,0});position(f,mover,{-.6f,0,0},{72,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::jolt_backend());check(w,"discrete sensor");steps(w,1);
    check(pose(f,mover).translation.x>.5f&&!history(w).count&&!raw(w).count,"no fabricated swept overlap");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){passthrough();lifecycle();raw_and_capacity();sleeping_and_motion();discrete();puts("Jolt sensors: final-pose geometry, no response, queries, lifecycle and atomic capacity PASS");}
