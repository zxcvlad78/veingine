#include "mesh_test_fixture.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
void sensor(Fixture &f,e::EcsEntity ent){
    check(e::ecs_add(f.ecs,ent,f.ids.sensor,nullptr)==e::ECS_OK,"author actual sparse 3D sensor");
}
void position(Fixture &f,e::EcsEntity ent,s::Vec3 at,s::Vec3 speed={}){
    auto t=pose(f,ent);t.translation=at;const p::Velocity3D v{speed,{}};
    check(e::ecs_set(f.ecs,ent,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.velocity,&v)==e::ECS_OK,"authored pose/velocity");
}
struct Events {p::PhysicsWorld *world{};p::PhysicsContactEvent3D rows[16]{};uint32_t count{},begin{},persist{},end{};};
bool event(void *opaque,const p::PhysicsContactEvent3D &v){
    auto &ev=*static_cast<Events *>(opaque);check(ev.count<16,"bounded test history");
    ev.rows[ev.count++]=v;switch(v.phase){case p::ContactPhase::begin:++ev.begin;break;case p::ContactPhase::persist:++ev.persist;break;case p::ContactPhase::end:++ev.end;break;}
    check(p::physics_step(ev.world).status==p::PhysicsStatus::busy&&p::physics_destroy(ev.world)==p::PhysicsStatus::busy,"no visitor reentry");
    return true;
}
Events history(p::PhysicsWorld *w,bool overlaps=true){
    Events ev{w};check((overlaps?p::physics_visit_overlap_events(w,event,&ev):p::physics_visit_contact_events(w,event,&ev)).status==p::PhysicsStatus::ok,"read actual history");return ev;
}
struct Pairs {p::PhysicsOverlap rows[16]{};uint32_t count{},solids{};bool stop{};};
bool overlap(void *opaque,const p::PhysicsOverlap &v){
    auto &o=*static_cast<Pairs *>(opaque);check(o.count<16&&v.a!=v.b&&(v.sensor_a||v.sensor_b)&&v.a.index<v.b.index,"canonical exact sensor pair");
    o.rows[o.count++]=v;return !o.stop;
}
bool solid(void *opaque,const p::PhysicsContact3D &v){check(v.separation<=0&&v.normal_impulse>=0,"actual solved solid");++static_cast<Pairs *>(opaque)->solids;return true;}
Pairs raw(p::PhysicsWorld *w){
    Pairs o{};check(p::physics_visit_overlaps(w,overlap,&o).status==p::PhysicsStatus::ok&&p::physics_visit_contacts(w,solid,&o).status==p::PhysicsStatus::ok,"separate raw overlap and solved contact");return o;
}
bool contains(const Pairs &o,e::EcsEntity a,e::EcsEntity b){
    for(uint32_t i=0;i<o.count;++i)if((o.rows[i].a==a&&o.rows[i].b==b)||(o.rows[i].a==b&&o.rows[i].b==a))return true;
    return false;
}
void passthrough(){
    auto f=fixture();auto cfg=config(4);cfg.gravity={};cfg.max_contact_pairs=4;cfg.max_overlap_pairs=4;
    const auto zone=spawn(f,body(p::Motion3D::static_body),box({.5f,1,1}),{});sensor(f,zone);
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.25f),{-1.05f,0,0});position(f,mover,{-1.05f,0,0},{30,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual native sensor world");
    check(!history(w).count&&!p::physics_stats(w).overlap_step&&!raw(w).count,"no fabricated snapshot before step");
    steps(w,1);const auto first=raw(w);
    check(first.count==1&&contains(first,zone,mover)&&!first.solids&&history(w).begin==1&&fabsf(pose(f,mover).translation.x+.55f)<.002f,"first tick actual final pose entrance");
    check(p::physics_stats(w).sensors==1&&p::physics_stats(w).overlap_step==1&&p::physics_stats(w).contact_step==1&&!history(w,false).count,"independent history step");
    p::PhysicsHit3D hit{};
    const p::Ray3D query{{.4f,3,0},{.4f,-3,0},1,1};
    check(p::physics_raycast(w,query,&hit).status==p::PhysicsStatus::ok&&!hit.hit,"default excludes sensor");
    auto sensor_ray=query;sensor_ray.sensors=p::SensorRayMode::only;
    check(p::physics_raycast(w,sensor_ray,&hit).status==p::PhysicsStatus::ok&&hit.hit&&hit.sensor&&hit.entity==zone&&fabsf(hit.position.y-1)<.01f,"actual native sensor-only ray");
    sensor_ray.sensors=p::SensorRayMode::include;
    check(p::physics_raycast(w,sensor_ray,&hit).status==p::PhysicsStatus::ok&&hit.hit&&hit.sensor,"include actual sensor");
    sensor_ray.sensors=p::SensorRayMode(255);
    check(p::physics_raycast(w,sensor_ray,&hit).status==p::PhysicsStatus::invalid,"invalid ray selector rejected");
    steps(w,1);check(history(w).persist==1&&raw(w).count==1,"native overlap persists");
    steps(w,1);check(history(w).persist==1&&raw(w).count==1,"native overlap persists again");
    steps(w,1);check(history(w).end==1&&!raw(w).count&&fabsf(velocity(f,mover).linear.x-30)<.001f&&fabsf(pose(f,mover).translation.x-.95f)<.002f,"actual pass-through without response");
    steps(w,1);check(!history(w).count,"end exactly once");
    const auto static_other=spawn(f,body(p::Motion3D::kinematic_body),sphere(.4f),{});steps(w,1);
    check(!raw(w).count,"non-dynamic pair excluded by policy");
    position(f,mover,{});auto mask=body(p::Motion3D::dynamic_body,2,2);
    check(e::ecs_set(f.ecs,mover,f.ids.body,&mask)==e::ECS_OK,"filter edit");steps(w,1);
    check(!raw(w).count&&e::ecs_alive(f.ecs,static_other),"bilateral mask excludes actual overlap");
    printf("3D sensor first-tick begin, two persists, end at x=.95; velocity 30 m/s unchanged\n");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void geometry_and_sensor_lifecycle(){
    auto f=fixture();auto cfg=config(5);cfg.gravity={};cfg.max_contact_pairs=5;cfg.max_overlap_pairs=5;
    const auto zone=spawn(f,body(p::Motion3D::static_body),sphere(.5f),{});sensor(f,zone);
    auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{.8f,.8f,0});
    const auto third=spawn(f,body(p::Motion3D::dynamic_body),sphere(.25f),{5,0,0});sensor(f,third);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"sphere geometry world");steps(w,1);
    check(!raw(w).count&&!history(w).count,"overlapping AABBs but separated spheres do not generate trigger");
    position(f,mover,{.85f,0,0});steps(w,1);check(history(w).begin==1&&!raw(w).solids,"true sphere overlap");
    check(e::ecs_remove(f.ecs,zone,f.ids.sensor)==e::ECS_OK,"toggle to actual solid");steps(w,1);
    check(history(w).end==1&&history(w,false).begin==1&&raw(w).solids&&pose(f,mover).translation.x>.85f,"solid response replaces sensor");
    sensor(f,zone);position(f,mover,{.85f,0,0});steps(w,1);
    check(history(w).begin==1&&history(w,false).end==1&&!raw(w).solids,"toggle back to sensor");
    sensor(f,mover);steps(w,1);auto o=raw(w);check(o.count==1&&o.rows[0].sensor_a&&o.rows[0].sensor_b,"both sensor ends, exactly one pair");
    Pairs stopped{};stopped.stop=true;check(p::physics_visit_overlaps(w,overlap,&stopped).status==p::PhysicsStatus::ok&&stopped.count==1,"visitor early stop");
    auto bad=pose(f,mover);bad.scale.x=2;check(e::ecs_set(f.ecs,mover,f.scene.local,&bad)==e::ECS_OK,"invalid pose edit");
    const auto before=p::physics_stats(w);check(p::physics_step(w).status==p::PhysicsStatus::invalid_transform&&p::physics_stats(w).overlap_step==before.overlap_step,"preflight preserves history");
    bad.scale.x=1;check(e::ecs_set(f.ecs,mover,f.scene.local,&bad)==e::ECS_OK,"restore pose");
    const auto old=mover;check(e::ecs_despawn(f.ecs,mover)==e::ECS_OK,"despawn exact generation");
    check(p::physics_visit_overlaps(w,overlap,&o).status==p::PhysicsStatus::stale,"raw stale generation rejected");
    mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{.85f,0,0});sensor(f,mover);
    check(old.index==mover.index&&old.generation!=mover.generation,"recycled ECS index");steps(w,1);
    const auto ev=history(w);check(ev.count==2&&ev.begin==1&&ev.end==1&&contains(raw(w),zone,mover),"exact End and new-generation Begin");
    check(e::ecs_despawn(f.ecs,zone)==e::ECS_OK,"remove earliest dense sensor");
    steps(w,1);check(history(w).end==1&&p::physics_stats(w).sensors==2,"dense native sensor index swap removal");
    position(f,third,{.85f,0,0});steps(w,1);check(raw(w).count==1&&contains(raw(w),third,mover),"remaining native sensor entries repaired");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void compound_sensor(){
    auto f=fixture();auto cfg=config(3);cfg.gravity={};cfg.max_overlap_pairs=4;cfg.compounds={1,2,2};
    const auto zone=spawn(f,body(p::Motion3D::static_body),{p::Shape3D::compound,{},0},{});sensor(f,zone);
    e::EcsEntity child[2]{};
    for(uint32_t i=0;i<2;++i){
        check(e::ecs_spawn(f.ecs,{&f.ids.compound_child,1},&child[i])==e::ECS_OK,"compound child required composition");
        const auto shape=box({.6f,.6f,.6f});s::Transform local{};local.translation.x=i?2.f:-2.f;
        const s::Parent parent{zone};
        check(e::ecs_set(f.ecs,child[i],f.ids.collider,&shape)==e::ECS_OK&&e::ecs_set(f.ecs,child[i],f.scene.local,&local)==e::ECS_OK&&e::ecs_set(f.ecs,child[i],f.scene.parent,&parent)==e::ECS_OK,"author actual child geometry");
    }
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-2,0,0}),gap=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{0,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual compound sensor");steps(w,1);
    check(raw(w).count==1&&contains(raw(w),zone,ball)&&!contains(raw(w),zone,gap)&&p::physics_stats(w).compound_children==2,"actual child overlap, not compound AABB gap");
    auto local=pose(f,child[0]);local.translation.x=0;check(e::ecs_set(f.ecs,child[0],f.scene.local,&local)==e::ECS_OK,"actual sensor child edit");
    steps(w,1);const auto ev=history(w);check(ev.begin==1&&ev.end==1&&contains(raw(w),zone,gap),"compound geometry replacement changes actual overlap");
    position(f,ball,{-2,0,0},{0,0,12});steps(w,1);check(fabsf(velocity(f,ball).linear.z-12)<.001f,"nonresponse compound preserves motion");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void mesh_sensor(){
    auto f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 0 0\nv 2 0 0\nv 0 2 0\nv 0 0 2\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    const auto h=request_mesh(as,"sensor.obj",mesh,sizeof(mesh)-1);
    const auto zone=spawn_mesh(f,source("sensor.obj",h),{p::Shape3D::convex_mesh,{},.01f},{});sensor(f,zone);
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.1f),{.3f,.3f,.3f});
    const auto gap=spawn(f,body(p::Motion3D::dynamic_body),sphere(.1f),{1.5f,1.5f,1.5f});
    auto cfg=mesh_config(as,3,1);cfg.gravity={};cfg.max_overlap_pairs=3;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual asset-owned convex sensor");steps(w,1);
    check(raw(w).count==1&&contains(raw(w),zone,ball)&&!contains(raw(w),zone,gap)&&p::physics_stats(w).mesh_shapes==1,"native tetrahedron narrowphase, not AABB");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);a::asset_release(as.server,h);a::asset_server_destroy(as.server);
}
void triangle_sensor(){
    auto f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 0 0\nv 0 0 3\nv 3 0 0\nf 1 2 3\n";
    const auto h=request_mesh(as,"triangle-sensor.obj",mesh,sizeof(mesh)-1);
    const auto zone=spawn_mesh(f,source("triangle-sensor.obj",h),{p::Shape3D::triangle_mesh,{},0},{});sensor(f,zone);
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{.6f,.2f,.6f});
    const auto gap=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{2.6f,.2f,2.6f});
    auto cfg=mesh_config(as,3,1,1);cfg.gravity={};cfg.max_overlap_pairs=3;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual BVH triangle sensor");steps(w,1);
    check(raw(w).count==1&&contains(raw(w),zone,ball)&&!contains(raw(w),zone,gap)&&!raw(w).solids&&p::physics_stats(w).triangle_shapes==1,"native triangle geometry not enclosing AABB");
    position(f,ball,{.6f,.2f,.6f},{0,-20,0});steps(w,1);
    check(history(w).persist==1&&fabsf(velocity(f,ball).linear.y+20)<.001f,"passes through real triangle without response");
    steps(w,1);check(history(w).end==1&&!raw(w).count,"exits actual triangle contact");
    // Dynamic sensor against the same solid concave asset must also work.
    check(e::ecs_remove(f.ecs,zone,f.ids.sensor)==e::ECS_OK,"restore actual triangle solid");sensor(f,ball);
    position(f,ball,{.6f,.2f,.6f});steps(w,1);
    check(history(w).begin==1&&contains(raw(w),zone,ball)&&!raw(w).solids,"dynamic sensor against actual solid triangle");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);check(a::asset_release(as.server,h)==a::ASSET_OK,"release triangle source");a::asset_server_destroy(as.server);
}
void discrete_policy(){
    auto f=fixture();auto cfg=config(2);cfg.gravity={};cfg.max_overlap_pairs=1;
    const auto zone=spawn(f,body(p::Motion3D::static_body),box({.1f,1,1}),{});sensor(f,zone);
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.1f),{-.6f,0,0});position(f,ball,{-.6f,0,0},{72,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"discrete sensor world");steps(w,1);
    check(pose(f,ball).translation.x>.5f&&!history(w).count&&!raw(w).count,"crossed entirely between fixed samples, no fabricated swept event");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void constraint_filter_and_sleep(){
    auto f=fixture();auto cfg=config(3);cfg.max_overlap_pairs=3;cfg.max_constraints=1;cfg.max_constraint_anchor=8;
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({4,.5f,4}),{0,-.5f,0});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,2,0});
    const auto zone=spawn(f,body(p::Motion3D::static_body),sphere(.5f),{3,.5f,0});sensor(f,zone);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"sleep sensor world");steps(w,300);
    check(fabsf(pose(f,mover).translation.y-.5f)<.02f&&!raw(w).count,"actual resting solid support");
    position(f,zone,{.6f,.5f,0});steps(w,1);
    check(history(w).begin==1&&contains(raw(w),zone,mover)&&raw(w).solids&&fabsf(velocity(f,mover).linear.x)<.001f,"static sensor edit into sleeping body, no lateral push");
    e::EcsEntity joint{};check(e::ecs_spawn(f.ecs,{&f.ids.constraint,1},&joint)==e::ECS_OK,"joint spawn");
    p::Constraint3D value{};value.kind=p::ConstraintKind3D::point;value.anchor_a={-.6f,0,0};
    const p::ConstraintBodies3D pair{zone,mover};
    check(e::ecs_set(f.ecs,joint,f.ids.constraint,&value)==e::ECS_OK&&e::ecs_set(f.ecs,joint,f.ids.constraint_bodies,&pair)==e::ECS_OK,"author collision-excluding constraint");
    steps(w,1);check(history(w).end==1&&!raw(w).count&&p::physics_stats(w).constraints==1,"constraint collision exclusion applies to native overlaps");
    value.collide_connected=true;check(e::ecs_set(f.ecs,joint,f.ids.constraint,&value)==e::ECS_OK,"enable native linked collision");
    steps(w,1);check(history(w).begin==1&&contains(raw(w),zone,mover)&&e::ecs_alive(f.ecs,floor),"linked collision reenabled");
    check(e::ecs_remove(f.ecs,zone,f.ids.sensor)==e::ECS_OK,"replace constrained sensor body");
    steps(w,1);check(history(w).end==1&&p::physics_stats(w).constraints==1,"joint retired and recreated before sensor body replaced");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void optional_raw_only(){
    auto f=fixture();auto cfg=config(2);cfg.gravity={};
    const auto zone=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{-1.05f,0,0});sensor(f,zone);
    const auto other=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{1.05f,0,0});
    position(f,zone,{-1.05f,0,0},{36,0,0});position(f,other,{1.05f,0,0},{-36,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual dynamic sensors with no event history");
    const auto bytes=p::physics_stats(w).core_allocated_bytes;
    steps(w,1);check(raw(w).count==1&&contains(raw(w),zone,other)&&!raw(w).solids&&
        p::physics_visit_overlap_events(w,event,nullptr).status==p::PhysicsStatus::unsupported&&
        !p::physics_stats(w).overlap_capacity&&!p::physics_stats(w).overlap_step&&p::physics_stats(w).core_allocated_bytes==bytes,
        "both moving proxies acquire actual first post-step pair; raw independent of history allocation");
    check(fabsf(velocity(f,zone).linear.x-36)<.001f&&fabsf(velocity(f,other).linear.x+36)<.001f,"both dynamics retain velocity");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void overflow_and_capabilities(){
    auto f=fixture();auto cfg=config(5);cfg.gravity={};cfg.max_contact_pairs=2;cfg.max_overlap_pairs=1;
    const auto zone=spawn(f,body(p::Motion3D::static_body),box({1,1,1}),{});sensor(f,zone);
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{.6f,0,0});
    const auto other=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-3,0,0});
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({.9f,.5f,.9f}),{10,-.5f,0});
    const auto solid_body=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{10,.48f,0});
    auto backend=p::bullet_backend(),unsupported=backend;unsupported.capabilities&=~p::physics_sensors;unsupported.overlaps=nullptr;
    auto old=backend;old.version=7;check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,old),"old ABI rejected");
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,unsupported),"overlap history requires native capability");
    auto without=cfg;without.max_overlap_pairs=0;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,without,unsupported);check(w,"optional unsupported backend");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!p::physics_stats(w).bodies,"sensor preflight before backend mutation");
    p::physics_destroy(w);w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"bounded overlap world");steps(w,1);
    const auto stats=p::physics_stats(w);check(stats.contact_pairs==1&&stats.overlap_pairs==1&&stats.contact_step==1&&stats.overlap_step==1,"both committed histories");
    position(f,other,{-.6f,0,0});const p::Load3D load{{},{},{.1f,0,0},{}};
    check(e::ecs_add(f.ecs,other,f.ids.load,&load)==e::ECS_OK,"queued load before overflow");const auto before=pose(f,other);
    check(p::physics_step(w).status==p::PhysicsStatus::overlap_capacity,"real overlap budget exceeded after solid capture");
    const auto failed=p::physics_stats(w);auto *pending=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,other,f.ids.load));
    check(failed.faulted&&failed.contact_step==stats.contact_step&&failed.overlap_step==stats.overlap_step&&
        failed.contact_pairs==stats.contact_pairs&&failed.overlap_pairs==stats.overlap_pairs&&pose(f,other).translation.x==before.translation.x&&
        pending&&pending->impulse.x==.1f&&velocity(f,other).linear.x==0&&e::ecs_alive(f.ecs,floor)&&e::ecs_alive(f.ecs,solid_body)&&e::ecs_alive(f.ecs,mover),"fault preserves both published histories, transform velocity and pending load");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){passthrough();geometry_and_sensor_lifecycle();compound_sensor();mesh_sensor();triangle_sensor();discrete_policy();constraint_filter_and_sleep();optional_raw_only();overflow_and_capabilities();puts("3D sensor native geometry, lifecycle, constraints, bounds and atomic publication PASS");}
