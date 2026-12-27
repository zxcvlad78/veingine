#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "../src/box2d3_internal.hpp"

namespace p=veingine::physics;
namespace d=veingine::physics::box2d3_detail;
namespace e=veingine::ecs;
using namespace veingine::physics::test;
namespace {
void tag(Fixture &f,e::EcsEntity ent){
    check(e::ecs_add(f.ecs,ent,f.ids.sensor2d,nullptr)==e::ECS_OK,"author sensor");
}
void position(Fixture &f,e::EcsEntity ent,p::Vec2 at){
    auto transform=pose(f,ent);transform.translation.x=at.x;transform.translation.y=at.y;
    check(e::ecs_set(f.ecs,ent,f.scene.local,&transform)==e::ECS_OK,"author position");
}
struct Observed {
    p::PhysicsOverlap2D pairs[32]{};
    uint32_t count{};
};
bool observe(void *opaque,const p::PhysicsOverlap2D &pair){
    auto &o=*static_cast<Observed *>(opaque);
    check(o.count<32&&(pair.sensor_a||pair.sensor_b)&&pair.a.index<pair.b.index,"canonical actual sensor pair");
    for(uint32_t i=0;i<o.count;++i)check(o.pairs[i].a!=pair.a||o.pairs[i].b!=pair.b,"unique raw sensor pair");
    o.pairs[o.count++]=pair;return true;
}
bool contains(const Observed &o,e::EcsEntity a,e::EcsEntity b){
    for(uint32_t i=0;i<o.count;++i){
        const auto &v=o.pairs[i];if((v.a==a&&v.b==b)||(v.a==b&&v.b==a))return true;
    }
    return false;
}
Observed raw(p::PhysicsWorld2D *w){
    Observed result{};
    check(p::physics2d_visit_overlaps(w,observe,&result).status==p::PhysicsStatus::ok,"raw native sensor snapshot");
    return result;
}
struct Events {p::PhysicsContactEvent2D values[32]{};uint32_t count{},begin{},persist{},end{};};
bool record(void *opaque,const p::PhysicsContactEvent2D &ev){
    auto &x=*static_cast<Events *>(opaque);check(x.count<32,"test event capacity");
    x.values[x.count++]=ev;
    switch(ev.phase){
        case p::ContactPhase::begin:++x.begin;break;
        case p::ContactPhase::persist:++x.persist;break;
        case p::ContactPhase::end:++x.end;break;
    }
    return true;
}
Events events(p::PhysicsWorld2D *w){
    Events result{};
    check(p::physics2d_visit_overlap_events(w,record,&result).status==p::PhysicsStatus::ok,"native sensor committed diff");
    return result;
}
bool contains_event(const Events &ev,e::EcsEntity a,e::EcsEntity b,p::ContactPhase phase){
    for(uint32_t i=0;i<ev.count;++i){
        const auto &x=ev.values[i];if(x.phase==phase&&((x.a==a&&x.b==b)||(x.a==b&&x.b==a)))return true;
    }
    return false;
}
bool stop(void *opaque,const p::PhysicsOverlap2D &){++*static_cast<uint32_t *>(opaque);return false;}
bool contact(void *,const p::PhysicsContact2D &){check(false,"native sensor is not a contact manifold");return false;}
void final_pose_and_queries(){
    auto f=fixture();auto cfg=config2_v3(3);cfg.gravity={};cfg.max_overlap_pairs=4;cfg.max_query_hits=3;
    const auto zone=spawn2(f,body(p::Motion2D::static_body),rectangle({.5f,1}),{0,0});tag(f,zone);
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{-1.05f,0},7,0,{{30,0},0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"native v3 sensor world");
    check(!raw(w).count&&!events(w).count&&!p::physics2d_stats(w).overlap_step,"no native snapshot before first step");
    steps2(w,1);
    const auto after=pose(f,mover);auto ev=events(w);
    check(fabsf(after.translation.x+.55f)<.003f&&contains(raw(w),zone,mover)&&raw(w).count==1&&
        ev.begin==1&&ev.count==1&&contains_event(ev,zone,mover,p::ContactPhase::begin),"actual post-step sensor begin");
    check(p::physics2d_stats(w).sensors==1&&p::physics2d_stats(w).overlap_pairs==1&&p::physics2d_stats(w).overlap_step==1&&
        events(w).begin==1&&p::physics2d_visit_contacts(w,contact,nullptr).status==p::PhysicsStatus::unsupported,"repeatable history, no fabricated contacts");
    p::PhysicsHit2D hit{};
    check(p::physics2d_raycast(w,{{.4f,3},{.4f,-3},1,1},&hit).status==p::PhysicsStatus::ok&&!hit.hit,"default ray excludes trigger");
    constexpr p::SensorRayMode modes[]{p::SensorRayMode::only,p::SensorRayMode::include};
    for(const auto mode:modes){
        check(p::physics2d_raycast(w,{{.4f,3},{.4f,-3},1,1,mode},&hit).status==p::PhysicsStatus::ok&&
            hit.entity==zone&&hit.sensor&&fabsf(hit.position.y-1)<.01f,"native sensor ray");
        const p::Sweep2D sweep{circle(.1f),{.4f,3},{.4f,-3},0,1,1,mode};
        check(p::physics2d_sweep(w,sweep,&hit).status==p::PhysicsStatus::ok&&hit.entity==zone&&hit.sensor,"native sensor sweep");
        const p::OverlapQuery2D q{circle(.1f),{{.4f,0},0},1,1,mode};
        p::PhysicsVolumeHit2D out[3]{};uint32_t n=77;
        check(p::physics2d_query_overlap(w,q,out,3,&n).status==p::PhysicsStatus::ok&&n==1&&out[0].entity==zone&&out[0].sensor&&
            p::physics2d_query_overlap(w,q,out,3,&n,zone).status==p::PhysicsStatus::ok&&!n,"native sensor volume exact ignore");
    }
    const p::Sweep2D excluded{circle(.1f),{.4f,3},{.4f,-3},0,1,1};
    check(p::physics2d_sweep(w,excluded,&hit).status==p::PhysicsStatus::ok&&!hit.hit,"default sweep excludes trigger");
    const p::OverlapQuery2D excluded_volume{circle(.1f),{{.4f,0},0},1,1};
    p::PhysicsVolumeHit2D out{};uint32_t n=77;
    check(p::physics2d_query_overlap(w,excluded_volume,&out,1,&n).status==p::PhysicsStatus::ok&&!n,"default volume excludes trigger");
    steps2(w,1);check(events(w).persist==1&&raw(w).count==1,"native persist at final pose");
    steps2(w,1);check(events(w).persist==1&&raw(w).count==1,"trigger crossing");
    steps2(w,1);check(events(w).end==1&&!raw(w).count&&fabsf(velocity2(f,mover).linear.x-30)<.001f&&
        fabsf(pose(f,mover).translation.x-.95f)<.003f,"native end without response");
    steps2(w,1);check(!events(w).count,"no repeated end");
    printf("Box2D3 final pose sensor begin at %.5f, two persists, end at .95, speed %.3f\n",double(after.translation.x),double(velocity2(f,mover).linear.x));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void transient_and_raw_without_history(){
    auto f=fixture();auto cfg=config2_v3(2);cfg.gravity={};cfg.max_overlap_pairs=0;
    const auto zone=spawn2(f,body(p::Motion2D::static_body),rectangle({.02f,.5f}),{0,0});tag(f,zone);
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.05f),{-.6f,0},7,0,{{90,0},0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"native sensor without history");
    steps2(w,1);
    check(fabsf(pose(f,mover).translation.x-.9f)<.003f&&fabsf(velocity2(f,mover).linear.x-90)<.001f&&
        !raw(w).count,"no invented transient swept sensor overlap");
    position(f,mover,{0,0});const p::Velocity2D rest{};
    check(e::ecs_set(f.ecs,mover,f.ids.velocity2d,&rest)==e::ECS_OK,"restore native visitor position");
    steps2(w,1);Events no_history{};
    check(raw(w).count==1&&contains(raw(w),zone,mover)&&!p::physics2d_stats(w).overlap_step&&
        p::physics2d_visit_overlap_events(w,record,&no_history).status==p::PhysicsStatus::unsupported,"actual raw overlap independent of optional history");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}

void static_kinematic_and_generations(){
    auto f=fixture();auto cfg=config2_v3(5);cfg.gravity={};cfg.max_overlap_pairs=8;
    const auto a=spawn2(f,body(p::Motion2D::static_body),circle(.8f),{0,0});tag(f,a);
    auto b=spawn2(f,body(p::Motion2D::static_body),circle(.3f),{0,0});
    const auto k=spawn2(f,body(p::Motion2D::kinematic_body),rectangle({.2f,.2f}),{0,.4f});
    const auto filtered=spawn2(f,body(p::Motion2D::static_body,2,2),circle(.2f),{0,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"static/kinematic native sensor world");
    steps2(w,1);
    auto o=raw(w);auto ev=events(w);
    check(o.count==2&&contains(o,a,b)&&contains(o,a,k)&&!contains(o,a,filtered)&&ev.begin==2,"native static/static and static/kinematic pairs and mask");
    uint32_t calls=0;check(p::physics2d_visit_overlaps(w,stop,&calls).status==p::PhysicsStatus::ok&&calls==1,"early raw visitor stop");
    auto filter=body(p::Motion2D::kinematic_body,1,2);
    check(e::ecs_set(f.ecs,k,f.ids.body2d,&filter)==e::ECS_OK,"asymmetric native mask edit");steps2(w,1);
    check(raw(w).count==1&&events(w).end==1&&events(w).persist==1,"bilateral filter");
    tag(f,b);steps2(w,1);o=raw(w);
    check(o.count==1&&o.pairs[0].sensor_a&&o.pairs[0].sensor_b&&events(w).persist==1,"sensor/sensor pair emitted once");
    check(e::ecs_remove(f.ecs,b,f.ids.sensor2d)==e::ECS_OK,"toggle other sensor to solid");steps2(w,1);
    check(raw(w).count==1&&events(w).persist==1,"same root pair persists");
    check(e::ecs_remove(f.ecs,a,f.ids.sensor2d)==e::ECS_OK,"remove final sensor");steps2(w,1);
    check(!raw(w).count&&events(w).end==1&&!p::physics2d_stats(w).sensors,"native sensor-to-solid end");
    tag(f,a);steps2(w,1);check(events(w).begin==1,"sensor recreated");
    const auto old=b;check(e::ecs_despawn(f.ecs,b)==e::ECS_OK,"despawn old visitor");
    Observed stale{};const auto r=p::physics2d_visit_overlaps(w,observe,&stale);
    check(r.status==p::PhysicsStatus::stale&&r.entity==old&&!stale.count,"rejected stale raw generation");
    b=spawn2(f,body(p::Motion2D::static_body),circle(.3f),{0,0});
    check(b.index==old.index&&b.generation!=old.generation,"recycled ECS index");
    steps2(w,1);ev=events(w);
    check(ev.count==2&&ev.begin==1&&ev.end==1&&contains_event(ev,a,old,p::ContactPhase::end)&&
        contains_event(ev,a,b,p::ContactPhase::begin)&&contains(raw(w),a,b),"generation-qualified native diff");
    position(f,a,{8,0});steps2(w,1);
    check(!raw(w).count&&events(w).end==1,"native teleported sensor exit");
    position(f,a,{0,0});steps2(w,1);
    check(raw(w).count==1&&events(w).begin==1,"native teleported sensor enter");
    auto invalid=pose(f,a);invalid.scale.x=2;
    check(e::ecs_set(f.ecs,a,f.scene.local,&invalid)==e::ECS_OK,"invalid authored scale");
    const auto committed=p::physics2d_stats(w).overlap_step;
    check(p::physics2d_step(w).status==p::PhysicsStatus::invalid_transform&&p::physics2d_stats(w).overlap_step==committed&&
        events(w).begin==1,"failed preflight preserves overlap diff");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void dynamic_sensor_and_overflow(){
    auto f=fixture();auto cfg=config2_v3(2);cfg.gravity={};cfg.max_overlap_pairs=2;
    const auto a=spawn2(f,body(p::Motion2D::dynamic_body),circle(.4f),{0,0});tag(f,a);
    spawn2(f,body(p::Motion2D::static_body),rectangle({.2f,1}),{0,0});
    p::Load2D load{};load.impulse={4,0};load.angular_impulse=.1f;
    check(e::ecs_add(f.ecs,a,f.ids.load2d,&load)==e::ECS_OK&&e::ecs_add(f.ecs,a,f.ids.ccd2d,nullptr)==e::ECS_OK,"authored sensor load and forbidden CCD");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"native dynamic sensor");
    check(p::physics2d_step(w).status==p::PhysicsStatus::invalid_ccd&&!p::physics2d_stats(w).bodies,"reject sensor CCD before native sync");
    check(e::ecs_remove(f.ecs,a,f.ids.ccd2d)==e::ECS_OK,"remove incompatible CCD");steps2(w,1);
    const auto v=velocity2(f,a);
    check(fabsf(v.linear.x-2)<.0001f&&fabsf(v.angular-.625f)<.001f&&raw(w).count==1,"actual dynamic sensor authored mass/inertia, no response");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);

    f=fixture();cfg=config2_v3(3);cfg.gravity={};cfg.max_overlap_pairs=1;
    const auto region=spawn2(f,body(p::Motion2D::static_body),rectangle({.5f,1}),{0,0});tag(f,region);
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{-1.05f,0},7,0,{{30,0},0});
    const auto other=spawn2(f,body(p::Motion2D::static_body),circle(.1f),{0,.7f});
    load={};load.impulse={.1f,0};check(e::ecs_add(f.ecs,mover,f.ids.load2d,&load)==e::ECS_OK,"pending load");
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"bounded overlap history");
    // Native solver actually moves the visitor into the region; the
    // second pair exceeds the history budget, so neither pose nor load
    // consumption nor partial event snapshot can publish to ECS.
    const auto before=pose(f,mover);const auto result=p::physics2d_step(w);const auto stats=p::physics2d_stats(w);
    const auto *pending=static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,mover,f.ids.load2d));
    check(result.status==p::PhysicsStatus::overlap_capacity&&stats.faulted&&!stats.overlap_step&&!stats.overlap_pairs&&
        pose(f,mover).translation.x==before.translation.x&&velocity2(f,mover).linear.x==30&&pending&&pending->impulse.x==.1f,
        "pair budget post-solve failure is atomic");
    Events ignored{};check(p::physics2d_visit_overlap_events(w,record,&ignored).status==p::PhysicsStatus::faulted&&!ignored.count,"faulted history unavailable");
    check(e::ecs_alive(f.ecs,other),"other visitor unaffected");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
struct Count {uint32_t count{};};
bool count_native(void *opaque,const p::BackendOverlap2D &){++static_cast<Count *>(opaque)->count;return true;}
void native_sleep_unchanged(){
    auto cfg=config2_v3(3);const auto backend=p::box2d3_backend();
    auto *opaque=backend.create(cfg);check(opaque,"native sleeping-body sensor fixture");
    auto &c=*static_cast<d::Context *>(opaque);
    check(backend.add(opaque,0,body(p::Motion2D::static_body,1,1),rectangle({4,.5f}),{{{0,-.5f},0},{}},false)&&
        backend.add(opaque,1,body(p::Motion2D::dynamic_body,1,3),circle(.5f),{{{0,2},0},{}},false)&&
        backend.add(opaque,2,body(p::Motion2D::static_body,2,1),rectangle({.5f,.5f}),{{{5,.5f},0},{}},true),
        "actual sleeping support and sensor");
    for(uint32_t i=0;i<180;++i)check(backend.step(opaque,1.f/60.f),"native sleep step");
    check(!b2Body_IsAwake(c.bodies[1]),"actual native body sleeps on solid support");
    check(backend.write(opaque,2,{{{0,.5f},0},{}},p::physics2d_write_position)&&!b2Body_IsAwake(c.bodies[1]),
        "nonresponse sensor movement does not wake physical body");
    check(backend.step(opaque,1.f/60.f),"overlap sleeping body");Count seen{};
    check(backend.overlaps(opaque,count_native,&seen)&&seen.count==1&&!b2Body_IsAwake(c.bodies[1]),"actual post-step sensor overlap without waking body");
    check(backend.remove(opaque,2)&&!b2Body_IsAwake(c.bodies[1]),"sensor removal does not wake body");
    backend.destroy(opaque);
}

void native_storage_reuse(){
    constexpr uint32_t capacity=257,visitors=128;
    auto cfg=config2_v3(capacity);cfg.gravity={};
    const auto backend=p::box2d3_backend();auto *opaque=backend.create(cfg);check(opaque,"native storage context");
    auto &c=*static_cast<d::Context *>(opaque);
    check(!c.sensor_slots&&!c.sensor_hits,"ordinary world has no sensor heap");
    const auto stationary=body(p::Motion2D::static_body);
    const auto add_visitor=[&](uint32_t i){
        check(backend.add(opaque,i,stationary,circle(.1f),{{{float(i%16)*.5f,float(i/16)*.5f},0},{}},false),"actual static visitor");
    };
    add_visitor(0);
    check(!c.sensor_slots&&!c.sensor_hits,"ordinary bodies no per-body sensor arrays");
    check(backend.add(opaque,visitors,stationary,rectangle({9,9}),{{{0,0},0},{}},true)&&
        backend.add(opaque,visitors+1,stationary,circle(.15f),{{{20,0},0},{}},true)&&
        backend.add(opaque,visitors+2,stationary,circle(.15f),{{{21,0},0},{}},true),"three independent actual sensors");
    check(c.sensor_count==3&&c.sensor_capacity==4&&!c.sensor_hits,"adaptive dense sensor index");
    check(backend.step(opaque,1.f/60.f),"actual first sensor step");Count seen{};
    check(backend.overlaps(opaque,count_native,&seen)&&seen.count==1&&c.sensor_hit_capacity==2,"one extra detection slot for short native reads");
    for(uint32_t i=1;i<visitors;++i)add_visitor(i);
    check(backend.step(opaque,1.f/60.f),"larger actual sensor step");seen={};
    check(backend.overlaps(opaque,count_native,&seen)&&seen.count==visitors&&c.sensor_hit_capacity==visitors+1,"full scratch re-reads complete native neighbourhood");
    seen={};check(backend.overlaps(opaque,count_native,&seen)&&seen.count==visitors,"short read preserves all roots");
    auto *scratch=c.sensor_hits;auto *dense=c.sensor_slots;
    check(backend.remove(opaque,visitors+1)&&c.sensor_count==2&&c.sensor_slots[1]==visitors+2&&
        c.sensor_slots==dense,"dense middle deletion swaps last without allocating");
    // Destroy one visitor after the native snapshot and immediately reuse
    // its body slot. The native old shape ID is invalid until a new step.
    check(backend.remove(opaque,0)&&backend.add(opaque,0,stationary,circle(.1f),{{{0,0},0},{}},false),"native visitor generation replacement");
    seen={};check(backend.overlaps(opaque,count_native,&seen)&&seen.count==visitors-1,"old native shape generation not aliased");
    check(backend.step(opaque,1.f/60.f),"new committed native pose");seen={};
    check(backend.overlaps(opaque,count_native,&seen)&&seen.count==visitors&&c.sensor_hits==scratch&&c.sensor_slots==dense,
        "native generations and stable high-water scratch");
    check(backend.remove(opaque,visitors)&&backend.remove(opaque,visitors+2)&&!c.sensor_count,"remove all dense sensors");
    seen={};check(backend.overlaps(opaque,count_native,&seen)&&!seen.count,"empty sensor index");
    printf("Box2D3 adaptive sensor heap: %u dense entries, %u native shape IDs, no ordinary per-body cache\n",
        c.sensor_capacity,c.sensor_hit_capacity);
    backend.destroy(opaque);
    cfg=config2_v3(3);cfg.gravity={};opaque=backend.create(cfg);check(opaque,"full-capacity sensor context");
    for(uint32_t i=0;i<3;++i)check(backend.add(opaque,i,stationary,circle(.2f),{{},{}},i==0),"actual full sensor neighbourhood");
    check(backend.step(opaque,1.f/60.f),"full sensor capacity step");
    auto &full=*static_cast<d::Context *>(opaque);
    for(uint32_t i=0;i<3;++i){seen={};check(backend.overlaps(opaque,count_native,&seen)&&seen.count==2&&full.sensor_hit_capacity==2,
        "max-bound full buffer does not truncate or grow");}
    backend.destroy(opaque);
}
}
int main(){final_pose_and_queries();transient_and_raw_without_history();static_kinematic_and_generations();dynamic_sensor_and_overflow();native_sleep_unchanged();native_storage_reuse();puts("Box2D3 native sensor lifecycle PASS");}
