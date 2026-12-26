#include "fixture2d.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
struct Events {
    p::PhysicsWorld2D *world{};
    p::PhysicsContactEvent2D events[32]{};
    uint32_t count{},begin{},persist{},end{};
};
bool record(void *opaque,const p::PhysicsContactEvent2D &event){
    auto &v=*static_cast<Events *>(opaque);
    check(v.count<32,"test event capacity");
    v.events[v.count++]=event;
    switch(event.phase){case p::ContactPhase::begin:++v.begin;break;case p::ContactPhase::persist:++v.persist;break;case p::ContactPhase::end:++v.end;break;}
    if(v.world)check(p::physics2d_step(v.world).status==p::PhysicsStatus::busy&&p::physics2d_destroy(v.world)==p::PhysicsStatus::busy,"event visitor reentry blocked");
    return true;
}
Events events(p::PhysicsWorld2D *w,bool sensor){
    Events v{};v.world=w;
    const auto r=sensor?p::physics2d_visit_overlap_events(w,record,&v):p::physics2d_visit_contact_events(w,record,&v);
    check(r.status==p::PhysicsStatus::ok,"read last committed pair events");return v;
}
bool pair(const p::PhysicsContactEvent2D &x,e::EcsEntity a,e::EcsEntity b){
    return (x.a==a&&x.b==b)||(x.a==b&&x.b==a);
}
struct Observed {
    p::PhysicsOverlap2D overlaps[16]{};
    uint32_t count{},solids{};
};
bool overlap(void *opaque,const p::PhysicsOverlap2D &v){
    auto &o=*static_cast<Observed *>(opaque);check(o.count<16&&v.a!=v.b&&(v.sensor_a||v.sensor_b),"actual canonical overlap flags");
    o.overlaps[o.count++]=v;return true;
}
bool solid(void *opaque,const p::PhysicsContact2D &v){
    auto &o=*static_cast<Observed *>(opaque);check(v.separation<=0&&v.normal_impulse>=0,"actual physical contact only");++o.solids;return true;
}
Observed raw(p::PhysicsWorld2D *w){
    Observed result{};
    check(p::physics2d_visit_overlaps(w,overlap,&result).status==p::PhysicsStatus::ok&&
          p::physics2d_visit_contacts(w,solid,&result).status==p::PhysicsStatus::ok,"raw contact and overlap are independent");
    return result;
}
void sensor(Fixture &f,e::EcsEntity entity){check(e::ecs_add(f.ecs,entity,f.ids.sensor2d,nullptr)==e::ECS_OK,"author sparse 2D sensor tag");}
void set_position(Fixture &f,e::EcsEntity entity,float x,float y){
    auto t=pose(f,entity);t.translation.x=x;t.translation.y=y;
    check(e::ecs_set(f.ecs,entity,f.scene.local,&t)==e::ECS_OK,"authored teleport");
}
bool contains(const Observed &o,e::EcsEntity a,e::EcsEntity b){
    for(uint32_t i=0;i<o.count;++i){const auto &v=o.overlaps[i];if((v.a==a&&v.b==b)||(v.a==b&&v.b==a))return true;}
    return false;
}
void native_sensor_passthrough(){
    auto f=fixture();auto cfg=config2(3);cfg.gravity={};cfg.max_contact_pairs=4;cfg.max_overlap_pairs=4;
    const auto trigger=spawn2(f,body(p::Motion2D::static_body),rectangle({.5f,1}),{0,0});sensor(f,trigger);
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.25f),{-1.05f,0},7,0,{{30,0},0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"actual native sensor world");
    check(p::physics2d_stats(w).overlap_step==0&&!events(w,true).count,"no snapshot before first step");
    steps2(w,1);
    // Initial pose is separated; final pose overlaps. IsTouching evaluated
    // before native integration would be one tick late.
    auto o=raw(w);auto ev=events(w,true);
    check(fabsf(pose(f,mover).translation.x+.55f)<.002f&&o.count==1&&contains(o,trigger,mover)&&!o.solids&&
        ev.begin==1&&ev.count==1&&pair(ev.events[0],trigger,mover),"exact post-native-step sensor begin, not pre-step stale flag");
    check(p::physics2d_stats(w).sensors==1&&p::physics2d_stats(w).overlap_step==1&&p::physics2d_stats(w).overlap_pairs==1&&
        p::physics2d_stats(w).contact_pairs==0&&p::physics2d_stats(w).contact_step==1,"independent history telemetry");
    check(events(w,true).begin==1&&!events(w,false).count,"repeatable event read without consuming pair history");
    // Sensor mode is explicit; by default the trigger must not intercept a
    // solid-object ray. A ray through the trigger away from mover sees it only with opt-in.
    p::PhysicsHit2D hit{};
    check(p::physics2d_raycast(w,{{.4f,3},{.4f,-3},1,1},&hit).status==p::PhysicsStatus::ok&&!hit.hit,"default ray excludes sensor");
    check(p::physics2d_raycast(w,{{.4f,3},{.4f,-3},1,1,p::SensorRayMode2D::only},&hit).status==p::PhysicsStatus::ok&&
        hit.entity==trigger&&hit.sensor&&fabsf(hit.position.y-1)<.02f,"sensor-only ray detects real native shape");
    check(p::physics2d_raycast(w,{{.4f,3},{.4f,-3},1,1,p::SensorRayMode2D::include},&hit).status==p::PhysicsStatus::ok&&hit.entity==trigger&&hit.sensor,"include sensor query");
    steps2(w,1);check(events(w,true).persist==1&&raw(w).count==1,"sensor persists while native geometry overlaps");
    steps2(w,1);check(events(w,true).persist==1&&raw(w).count==1,"crossing through no-response fixture");
    steps2(w,1);check(events(w,true).end==1&&!raw(w).count&&fabsf(velocity2(f,mover).linear.x-30)<.001f&&
        fabsf(pose(f,mover).translation.x-.95f)<.002f,"sensor end at native final pose and zero response");
    steps2(w,1);check(!events(w,true).count,"no repeated end");
    // Sensor eligibility is native: filtered pairs and static/kinematic pairs
    // have no overlap event, irrespective of bounding geometry.
    const auto other=spawn2(f,body(p::Motion2D::kinematic_body),circle(.3f),{0,0});
    steps2(w,1);check(!raw(w).count,"native sensor vs kinematic does not produce static/kinematic contact");
    set_position(f,mover,0,0);auto b=body(p::Motion2D::dynamic_body,2,2);
    check(e::ecs_set(f.ecs,mover,f.ids.body2d,&b)==e::ECS_OK,"filter edit");
    steps2(w,1);check(!raw(w).count,"native sensor mask excludes dynamic body");
    check(e::ecs_alive(f.ecs,other),"kinematic still alive");
    printf("2D sensor first-tick begin, two persists, end at committed x=.95; mover speed %.1f (no response)\n",double(velocity2(f,mover).linear.x));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void sensor_transitions_and_generations(){
    auto f=fixture();auto cfg=config2(3);cfg.gravity={};cfg.max_contact_pairs=4;cfg.max_overlap_pairs=4;
    const auto zone=spawn2(f,body(p::Motion2D::static_body),rectangle({.5f,.5f}),{0,0});sensor(f,zone);
    auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{.85f,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"transition world");
    steps2(w,1);check(events(w,true).begin==1&&!raw(w).solids,"initial overlap without solid response");
    check(e::ecs_remove(f.ecs,zone,f.ids.sensor2d)==e::ECS_OK,"remove authored sensor");
    steps2(w,1);
    check(events(w,true).end==1&&events(w,false).begin==1&&raw(w).solids&&!raw(w).count&&
           pose(f,mover).translation.x>.85f,"actual recreated solid fixture responds and pair kind changes independently");
    // Explicitly position inside again and restore the sensor tag.
    sensor(f,zone);set_position(f,mover,.85f,0);
    steps2(w,1);
    check(events(w,true).begin==1&&events(w,false).end==1&&!raw(w).solids,"sensor toggle removes solved manifold and starts overlap");
    // Rejected preflight does not overwrite the last committed diff.
    auto invalid=pose(f,mover);invalid.scale.x=2;
    check(e::ecs_set(f.ecs,mover,f.scene.local,&invalid)==e::ECS_OK,"bad scale");
    const auto before=p::physics2d_stats(w);
    check(p::physics2d_step(w).status==p::PhysicsStatus::invalid_transform&&p::physics2d_stats(w).overlap_step==before.overlap_step&&
        p::physics2d_stats(w).contact_step==before.contact_step&&events(w,true).begin==1,"invalid authored edit preserves both committed histories");
    invalid.scale.x=1;check(e::ecs_set(f.ecs,mover,f.scene.local,&invalid)==e::ECS_OK,"restore scale");
    const auto old=mover;check(e::ecs_despawn(f.ecs,mover)==e::ECS_OK,"remove overlapping generation");
    Observed o{};auto stale=p::physics2d_visit_overlaps(w,overlap,&o);
    check(stale.status==p::PhysicsStatus::stale&&stale.entity==old,"raw overlap cannot expose despawned generation before next step");
    p::PhysicsHit2D stale_hit{};const auto stale_ray=p::physics2d_raycast(w,{{.85f,3},{.85f,-3},1,1},&stale_hit);
    check(stale_ray.status==p::PhysicsStatus::stale&&stale_ray.entity==old&&!stale_hit.hit,"raw ray rejects despawned generation");
    mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{.85f,0});
    check(mover.index==old.index&&mover.generation!=old.generation,"exact reused ECS index");
    steps2(w,1);const auto e2=events(w,true);
    check(e2.count==2&&e2.end==1&&e2.begin==1,"old generation end/new generation begin");
    for(uint32_t i=0;i<e2.count;++i)check(pair(e2.events[i],zone,e2.events[i].phase==p::ContactPhase::end?old:mover),"generation exact pair");
    check(raw(w).count==1&&contains(raw(w),zone,mover),"raw overlap resolves only new generation");
    // Dynamic sensor vs static sensor yields one pair with both sensor flags.
    sensor(f,mover);steps2(w,1);o=raw(w);
    check(o.count==1&&o.overlaps[0].sensor_a&&o.overlaps[0].sensor_b&&events(w,true).persist==1,"two sensors yield one canonical overlap pair");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void moved_sensor_sleep_and_snapshot(){
    auto f=fixture();auto cfg=config2(3);cfg.max_contact_pairs=2;cfg.max_overlap_pairs=2;
    const auto floor=spawn2(f,body(p::Motion2D::static_body),rectangle({4,.5f}),{0,-.5f});
    const auto b=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,2});
    const auto region=spawn2(f,body(p::Motion2D::static_body),rectangle({.5f,.5f}),{5,.5f});sensor(f,region);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"sensor moving into sleeping native body");
    steps2(w,180);check(raw(w).solids==1&&events(w,false).persist==1&&fabsf(velocity2(f,b).linear.y)<.001f,"real solid floor before sensor moved");
    set_position(f,region,0,.5f);steps2(w,1);
    check(raw(w).count==1&&contains(raw(w),region,b)&&events(w,true).begin==1&&events(w,false).persist==1&&
        raw(w).solids==1,"teleported sensor overlaps sleeping body at final pose without impairing solid contact");
    check(fabsf(pose(f,b).translation.y-.5f)<.03f,"sensor has no response");
    set_position(f,region,5,.5f);steps2(w,1);
    check(events(w,true).end==1&&raw(w).solids==1&&events(w,false).persist==1,"sensor exit doesn't fake solid contact end");
    check(e::ecs_despawn(f.ecs,b)==e::ECS_OK,"remove solid contact generation");
    Observed stale{};const auto result=p::physics2d_visit_contacts(w,solid,&stale);
    check(result.status==p::PhysicsStatus::stale&&result.entity==b&&!stale.solids,"raw solid query rejects stale generation");
    steps2(w,1);
    check(events(w,false).end==1&&pair(events(w,false).events[0],floor,b),"solid contact historical end");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void sensor_index_removal_and_transient_limit(){
    auto f=fixture();auto cfg=config2(6);cfg.gravity={};cfg.max_overlap_pairs=3;
    e::EcsEntity zones[3]{},bodies[3]{};
    for(uint32_t i=0;i<3;++i){
        const float x=float(i)*3;
        zones[i]=spawn2(f,body(p::Motion2D::static_body),rectangle({.6f,.6f}),{x,0});sensor(f,zones[i]);
        bodies[i]=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{x,0});
    }
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"three native sensor slots");
    steps2(w,1);check(raw(w).count==3&&events(w,true).begin==3,"all sensors active");
    const auto old=zones[1];check(e::ecs_despawn(f.ecs,old)==e::ECS_OK,"remove middle native sensor");
    steps2(w,1);auto o=raw(w);auto diff=events(w,true);
    check(o.count==2&&contains(o,zones[0],bodies[0])&&contains(o,zones[2],bodies[2])&&
          diff.end==1&&diff.persist==2&&p::physics2d_stats(w).sensors==2,"sensor slot compaction preserves moved index");
    zones[1]=spawn2(f,body(p::Motion2D::static_body),rectangle({.6f,.6f}),{3,0});sensor(f,zones[1]);
    check(zones[1].index==old.index&&zones[1].generation!=old.generation,"sensor generation recycled");
    steps2(w,1);o=raw(w);diff=events(w,true);
    check(o.count==3&&contains(o,zones[1],bodies[1])&&diff.begin==1&&diff.persist==2,"recycled sensor slot holds exact new entity generation");
    check(e::ecs_despawn(f.ecs,zones[2])==e::ECS_OK,"remove relocated dense sensor");steps2(w,1);
    check(raw(w).count==2&&events(w,true).persist==2&&events(w,true).end==1,"relocated native sensor removal updates dense index");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);

    // Events are post-fixed-tick snapshots, not swept triggers. This very
    // fast passage begins and finishes between the two committed poses.
    f=fixture();cfg=config2(2);cfg.gravity={};cfg.max_overlap_pairs=1;
    const auto thin=spawn2(f,body(p::Motion2D::static_body),rectangle({.05f,.5f}),{0,0});sensor(f,thin);
    const auto fast=spawn2(f,body(p::Motion2D::dynamic_body),circle(.1f),{-.8f,0},7,0,{{100,0},0});
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"transient sensor fixture");
    steps2(w,1);
    check(pose(f,fast).translation.x>.8f&&fabsf(velocity2(f,fast).linear.x-100)<.01f&&
        !raw(w).count&&!events(w,true).count,"no fabricated swept overlap beyond committed snapshot");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void capacities_and_fault_atomicity(){
    auto f=fixture();auto cfg=config2(3);cfg.max_contact_pairs=1;cfg.max_overlap_pairs=1;
    spawn2(f,body(p::Motion2D::static_body),rectangle({4,.5f}),{0,-.5f});
    const auto a=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{-1,.5f});
    const auto b=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{1,.5f});
    p::Load2D load{};load.impulse.x=1;check(e::ecs_add(f.ecs,a,f.ids.load2d,&load)==e::ECS_OK,"queue before capacity failure");
    const auto pa=pose(f,a),pb=pose(f,b);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"bounded solid history");
    check(p::physics2d_step(w).status==p::PhysicsStatus::contact_capacity&&p::physics2d_stats(w).faulted&&
        p::physics2d_stats(w).contact_step==0&&p::physics2d_stats(w).overlap_step==0&&
        pose(f,a).translation.x==pa.translation.x&&pose(f,b).translation.y==pb.translation.y&&
        static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,a,f.ids.load2d))->impulse.x==1,"solid overflow faults world without partial publication");
    Events hidden{};check(p::physics2d_visit_contact_events(w,record,&hidden).status==p::PhysicsStatus::faulted&&!hidden.count,"no events from faulted snapshot");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);

    f=fixture();cfg=config2(4);cfg.max_contact_pairs=2;cfg.max_overlap_pairs=1;
    const auto floor=spawn2(f,body(p::Motion2D::static_body),rectangle({4,.5f}),{0,-.5f});
    const auto region=spawn2(f,body(p::Motion2D::static_body),rectangle({2,1}),{8,.5f});sensor(f,region);
    const auto one=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{-1,.5f});
    const auto two=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{1,.5f});
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"bounded overlap history");
    steps2(w,120);const auto prior=p::physics2d_stats(w);check(prior.contact_pairs==2&&prior.overlap_pairs==0,"prior committed pair snapshots");
    // New sensor overlaps both bodies, solid capture succeeds but overlap
    // capture exceeds capacity; neither history is allowed to commit.
    set_position(f,region,0,.5f);load={};load.impulse.x=1;check(e::ecs_add(f.ecs,one,f.ids.load2d,&load)==e::ECS_OK,"queue before overlap overflow");
    const auto p1=pose(f,one),p2=pose(f,two);
    const auto result=p::physics2d_step(w);const auto after=p::physics2d_stats(w);
    check(result.status==p::PhysicsStatus::overlap_capacity&&after.faulted&&after.contact_step==prior.contact_step&&
        after.overlap_step==prior.overlap_step&&after.contact_pairs==prior.contact_pairs&&after.overlap_pairs==prior.overlap_pairs&&
        pose(f,one).translation.x==p1.translation.x&&pose(f,two).translation.y==p2.translation.y&&
        static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,one,f.ids.load2d))->impulse.x==1,"dual history commit atomic on second overflow");
    check(e::ecs_alive(f.ecs,floor)&&p::physics2d_visit_overlap_events(w,record,&hidden).status==p::PhysicsStatus::faulted,"failed overlap inaccessible");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void capabilities(){
    auto f=fixture();auto cfg=config2(1);
    auto backend=p::box2d_backend();backend.capabilities&=~p::physics2d_sensors;backend.overlaps=nullptr;
    auto bad=cfg;bad.max_overlap_pairs=1;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,bad,backend),"reject requested unavailable overlap capability");
    const auto ent=spawn2(f,body(p::Motion2D::static_body),rectangle({.5f,.5f}),{0,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"native backend with sensor capability disabled");steps2(w,1);
    Observed o{};Events events{};p::PhysicsHit2D hit{};
    check(p::physics2d_visit_overlaps(w,overlap,&o).status==p::PhysicsStatus::unsupported&&
        p::physics2d_visit_overlap_events(w,record,&events).status==p::PhysicsStatus::unsupported&&
        p::physics2d_visit_contact_events(w,record,&events).status==p::PhysicsStatus::unsupported&&
        p::physics2d_raycast(w,{{0,3},{0,-3},1,1,p::SensorRayMode2D::include},&hit).status==p::PhysicsStatus::unsupported,"capabilities and tracking explicit");
    sensor(f,ent);check(p::physics2d_step(w).status==p::PhysicsStatus::unsupported&&!p::physics2d_stats(w).faulted&&
        p::physics2d_stats(w).bodies==1&&ray2(w,{0,3},{0,-3}).entity==ent,"unsupported sensor preflight leaves old solid");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){native_sensor_passthrough();sensor_transitions_and_generations();moved_sensor_sleep_and_snapshot();sensor_index_removal_and_transient_limit();capacities_and_fault_atomicity();capabilities();puts("Physics2D contact/sensor lifecycle PASS");}
