#include "fixture2d.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
void move(Fixture &f,e::EcsEntity ent,p::Vec2 where,p::Vec2 speed={}){
    auto t=pose(f,ent);t.translation.x=where.x;t.translation.y=where.y;
    const p::Velocity2D v{speed,0};
    check(e::ecs_set(f.ecs,ent,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.velocity2d,&v)==e::ECS_OK,"authored native motion");
}
void opt_in(Fixture &f,e::EcsEntity ent){check(e::ecs_add(f.ecs,ent,f.ids.ccd2d,nullptr)==e::ECS_OK,"actual sparse CCD tag");}
p::RigidBody2D heavy(uint32_t group=1,uint32_t mask=1){auto b=body(p::Motion2D::dynamic_body,group,mask);b.mass=100;return b;}
bool count_overlap(void *opaque,const p::PhysicsOverlap2D &){++*static_cast<uint32_t *>(opaque);return true;}
bool count_event(void *opaque,const p::PhysicsOverlapEvent2D &){++*static_cast<uint32_t *>(opaque);return true;}
void actual_dynamic_tunnelling(){
    auto f=fixture();auto cfg=config2(2);cfg.gravity={};cfg.max_contact_pairs=1;
    const auto target=spawn2(f,heavy(),rectangle({.04f,.6f}),{0,0});
    auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.15f),{-.6f,0},7,0,{{90,0},0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"native optional 2D CCD world");
    steps2(w,1);const float control=pose(f,mover).translation.x;
    check(control>.8f&&fabsf(velocity2(f,target).linear.x)<.001f&&!p::physics2d_stats(w).ccd_bodies,"nonbullet dynamic body tunnels through actual dynamic thin body");
    move(f,mover,{-.6f,0},{90,0});move(f,target,{0,0});opt_in(f,mover);steps2(w,1);
    const float enabled=pose(f,mover).translation.x,impact=velocity2(f,target).linear.x;
    check(enabled<-.08f&&enabled>-.5f&&impact>1&&impact<3&&p::physics2d_stats(w).ccd_bodies==1&&fabsf(velocity2(f,mover).linear.x)<3,"actual native dynamic CCD transfers momentum rather than tunnelling");
    check(pose(f,mover).translation.z==7,"render layer untouched");
    check(e::ecs_remove(f.ecs,mover,f.ids.ccd2d)==e::ECS_OK,"remove authored bullet tag");
    move(f,mover,{-.6f,0},{90,0});move(f,target,{0,0});steps2(w,1);
    check(pose(f,mover).translation.x>.8f&&!p::physics2d_stats(w).ccd_bodies&&fabsf(velocity2(f,target).linear.x)<.001f,"native bullet reset on same live body");
    opt_in(f,mover);move(f,mover,{-.6f,0},{90,0});move(f,target,{0,0});steps2(w,1);
    check(pose(f,mover).translation.x<-.08f,"native bullet enabled again");
    const auto old=mover;check(e::ecs_despawn(f.ecs,mover)==e::ECS_OK,"remove actual bullet body");
    mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.15f),{-.6f,0},7,0,{{90,0},0});
    check(mover.index==old.index&&mover.generation!=old.generation,"recycled generation");
    move(f,target,{0,0});steps2(w,1);
    check(pose(f,mover).translation.x>.8f&&!p::physics2d_stats(w).ccd_bodies&&fabsf(velocity2(f,target).linear.x)<.001f,"native recycled body has no stale flag");
    printf("2D dynamic CCD control x=%.5f; enabled x=%.5f target velocity=%.5f; reset/reuse pass\n",double(control),double(enabled),double(impact));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void static_default_sensor_and_validation(){
    auto f=fixture();auto cfg=config2(2);cfg.gravity={};
    const auto wall=spawn2(f,body(p::Motion2D::static_body),rectangle({.04f,.6f}),{0,0});
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.15f),{-.6f,0},7,0,{{90,0},0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"native normal static continuous world");
    steps2(w,1);const float control=pose(f,mover).translation.x;
    check(control<-.08f&&!p::physics2d_stats(w).ccd_bodies,"native default dynamic-static CCD remains enabled");
    move(f,mover,{-.6f,0},{90,0});opt_in(f,mover);steps2(w,1);
    check(fabsf(pose(f,mover).translation.x-control)<.005f,"bullet does not disable normal static collision");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();cfg=config2(3);cfg.gravity={};cfg.max_overlap_pairs=3;
    const auto zone=spawn2(f,body(p::Motion2D::static_body),rectangle({.04f,.6f}),{0,0});
    check(e::ecs_add(f.ecs,zone,f.ids.sensor2d,nullptr)==e::ECS_OK,"native passable sensor");
    const auto ignored=spawn2(f,heavy(2,2),rectangle({.04f,.6f}),{.4f,0});
    const auto solid=spawn2(f,body(p::Motion2D::dynamic_body),circle(.15f),{-.6f,0},7,0,{{90,0},0});opt_in(f,solid);
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"actual native bullet and filter/sensor world");steps2(w,1);
    uint32_t overlaps=0,events=0;
    check(pose(f,solid).translation.x>.8f&&fabsf(velocity2(f,solid).linear.x-90)<.01f&&fabsf(velocity2(f,ignored).linear.x)<.001f&&
        p::physics2d_visit_overlaps(w,count_overlap,&overlaps).status==p::PhysicsStatus::ok&&
        p::physics2d_visit_overlap_events(w,count_event,&events).status==p::PhysicsStatus::ok&&!overlaps&&!events,"native bullet respects masks/sensors; no invented swept trigger");
    opt_in(f,zone);const p::Load2D load{{},{.1f,0},0,0};check(e::ecs_add(f.ecs,solid,f.ids.load2d,&load)==e::ECS_OK,"queued load");
    const auto before=pose(f,solid);check(p::physics2d_step(w).status==p::PhysicsStatus::invalid_ccd&&pose(f,solid).translation.x==before.translation.x&&
        p::physics2d_stats(w).ccd_bodies==1&&static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,solid,f.ids.load2d))->impulse.x==.1f,"static CCD invalid before native mutation");
    check(e::ecs_remove(f.ecs,zone,f.ids.ccd2d)==e::ECS_OK&&e::ecs_add(f.ecs,solid,f.ids.sensor2d,nullptr)==e::ECS_OK,"dynamic sensor plus bullet requested");
    check(p::physics2d_step(w).status==p::PhysicsStatus::invalid_ccd,"sensor mover cannot use solid CCD");
    check(e::ecs_remove(f.ecs,solid,f.ids.sensor2d)==e::ECS_OK,"restore valid solid mover");
    steps2(w,1);check(static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,solid,f.ids.load2d))->impulse.x==0,"pending load later consumed");
    p::physics2d_destroy(w);
    auto backend=p::box2d_backend();backend.capabilities&=~p::physics2d_ccd;backend.configure_ccd=nullptr;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"native backend optional CCD absent");
    check(p::physics2d_step(w).status==p::PhysicsStatus::unsupported&&!p::physics2d_stats(w).bodies,"unsupported CCD fails before native body sync");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
    (void)wall;
}
bool reject(void *,uint32_t,bool){return false;}
void backend_failure(){
    auto f=fixture();auto cfg=config2(1);cfg.gravity={};
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{});opt_in(f,mover);
    const p::Load2D load{{},{1,0},0,0};check(e::ecs_add(f.ecs,mover,f.ids.load2d,&load)==e::ECS_OK,"pending before native CCD config failure");
    auto backend=p::box2d_backend();backend.configure_ccd=reject;
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"native fault injection world");
    check(p::physics2d_step(w).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&!p::physics2d_stats(w).ccd_bodies&&
        pose(f,mover).translation.x==0&&velocity2(f,mover).linear.x==0&&static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,mover,f.ids.load2d))->impulse.x==1,"native CCD failure no partial publication");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){actual_dynamic_tunnelling();static_default_sensor_and_validation();backend_failure();puts("Native 2D CCD dynamic bullet policy, filters, reset and atomic failure PASS");}
