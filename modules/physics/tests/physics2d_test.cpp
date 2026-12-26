#include "test_fixture.hpp"
#include "veingine/physics/physics2d.hpp"
#include "veingine/physics/box2d.hpp"

namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::PhysicsConfig2D config2(uint32_t count){
    return {count,16666667,{0,-9.81f},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};
}
p::Collider2D circle(float radius){return {p::Shape2D::circle,{radius,0}};}
p::Collider2D rectangle(p::Vec2 extents){return {p::Shape2D::box,extents};}
e::EcsEntity spawn2(Fixture &f,const p::RigidBody2D &b,const p::Collider2D &c,p::Vec2 at,float z=7,float angle=0,p::Velocity2D v={}){
    e::EcsEntity ent{};check(e::ecs_spawn(f.ecs,{&f.ids.body2d,1},&ent)==e::ECS_OK&&
        e::ecs_has(f.ecs,ent,f.ids.collider2d)&&e::ecs_has(f.ecs,ent,f.ids.velocity2d)&&e::ecs_has(f.ecs,ent,f.scene.parent)&&
        !e::ecs_has(f.ecs,ent,f.ids.body)&&!e::ecs_has(f.ecs,ent,f.ids.load2d),"2D required ECS composition only");
    s::Transform t{{at.x,at.y,z},{0,0,sinf(angle*.5f),cosf(angle*.5f)},{1,1,1}};
    check(e::ecs_set(f.ecs,ent,f.ids.body2d,&b)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.collider2d,&c)==e::ECS_OK&&
        e::ecs_set(f.ecs,ent,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.velocity2d,&v)==e::ECS_OK,"authored 2D body");
    return ent;
}
p::Velocity2D velocity2(const Fixture &f,e::EcsEntity ent){
    const auto *v=static_cast<const p::Velocity2D *>(e::ecs_get_const(f.ecs,ent,f.ids.velocity2d));check(v,"actual 2D velocity");return *v;
}
void steps2(p::PhysicsWorld2D *w,uint32_t n){
    for(uint32_t i=0;i<n;++i){const auto r=p::physics2d_step(w);if(r.status!=p::PhysicsStatus::ok){
        fprintf(stderr,"2D step %u: %s (%u/%u)\n",i,p::physics_status_text(r.status),r.entity.index,r.entity.generation);exit(1);}}
}
p::PhysicsHit2D ray2(p::PhysicsWorld2D *w,p::Vec2 a,p::Vec2 b,uint32_t group=1,uint32_t mask=1){
    p::PhysicsHit2D hit{};check(p::physics2d_raycast(w,{a,b,group,mask},&hit).status==p::PhysicsStatus::ok,"real native 2D ray");return hit;
}
struct Touch {p::PhysicsWorld2D *w; e::EcsEntity floor,ball;uint32_t count{};float impulse{},normal_y{};};
bool touches(void *opaque,const p::PhysicsContact2D &c){
    auto &t=*static_cast<Touch *>(opaque);
    if((c.a==t.floor&&c.b==t.ball)||(c.a==t.ball&&c.b==t.floor)){
        ++t.count;t.impulse+=c.normal_impulse;t.normal_y=c.a==t.floor?c.normal_a_to_b.y:-c.normal_a_to_b.y;
        check(c.separation<=0&&fabsf(c.point.y)<.05f,"actual floor contact geometry");
    }
    check(p::physics2d_step(t.w).status==p::PhysicsStatus::busy&&p::physics2d_destroy(t.w)==p::PhysicsStatus::busy,"query owner non-reentrant");
    return true;
}
bool one_touch(void *opaque,const p::PhysicsContact2D &){++*static_cast<uint32_t *>(opaque);return false;}
void real_geometry_and_wake(){
    auto f=fixture();const auto floor=spawn2(f,body(p::Motion2D::static_body),rectangle({8,.5f}),{0,-.5f});
    const auto ball=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,3},12);
    const auto filtered=spawn2(f,body(p::Motion2D::dynamic_body,2,2),circle(.4f),{4,3});
    const auto slanted=spawn2(f,body(p::Motion2D::static_body),rectangle({1,.25f}),{-4,2},1,1.57079632679f);
    auto cfg=config2(4);auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"native Box2D world");
    steps2(w,180);
    const auto t=pose(f,ball);check(fabsf(t.translation.y-.5f)<.03f&&t.translation.z==12&&fabsf(velocity2(f,ball).linear.y)<.03f,"circle actual floor, preserve render layer");
    check(pose(f,filtered).translation.y<-10,"collision masks filter real falling shape");
    const auto hit=ray2(w,{0,3},{0,-2});
    check(hit.entity==ball&&fabsf(hit.position.y-(t.translation.y+.5f))<.025f&&hit.normal.y>.99f,"actual near circle ray");
    check(!ray2(w,{-3.4f,4},{-3.4f,1.1f}).hit&&ray2(w,{-4,4},{-4,1.1f}).entity==slanted,"rotated thin box actual gap");
    check(!ray2(w,{0,3},{0,-2},2,2).hit&&!ray2(w,{0,3},{0,-2},1,0).hit,"filtered ray");
    Touch touch{w,floor,ball};check(p::physics2d_visit_contacts(w,touches,&touch).status==p::PhysicsStatus::ok&&touch.count&&touch.normal_y>.99f,"actual contact manifold");
    uint32_t visits=0;check(p::physics2d_visit_contacts(w,one_touch,&visits).status==p::PhysicsStatus::ok&&visits==1,"native early visitor stop");
    auto moved=pose(f,floor);moved.translation.y=-2.5f;
    check(e::ecs_set(f.ecs,floor,f.scene.local,&moved)==e::ECS_OK,"move sleeping support");steps2(w,1);
    check(velocity2(f,ball).linear.y<-.1f,"actual moved support wakes sleeping body");
    steps2(w,180);check(fabsf(pose(f,ball).translation.y+1.5f)<.03f,"settle on relocated support");
    check(e::ecs_despawn(f.ecs,floor)==e::ECS_OK,"erase floor");steps2(w,1);
    check(velocity2(f,ball).linear.y<-.1f&&p::physics2d_stats(w).bodies==3,"removed support wakes sleeping body");
    const auto replacement=spawn2(f,body(p::Motion2D::static_body),circle(.6f),{0,4});
    check(replacement.index==floor.index&&replacement.generation!=floor.generation,"exact recycled index");
    steps2(w,1);check(ray2(w,{0,6},{0,2}).entity==replacement&&p::physics2d_stats(w).bodies==4,"actual generation-safe native slot");
    printf("Box2D actual support y=%.5f contact manifold points=%u native normal_y=%.5f\n",double(t.translation.y),touch.count,double(touch.normal_y));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void loads_kinematic_and_atomic(){
    auto f=fixture();auto cfg=config2(4);cfg.gravity={};
    const auto rotor=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,0},33);
    const auto mover=spawn2(f,body(p::Motion2D::kinematic_body),rectangle({.4f,.4f}),{-5,-5},2,0,{{2,0},.5f});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"native dynamic and kinematic world");
    p::Load2D load{};load.impulse={4,0};load.angular_impulse=.25f;
    check(e::ecs_add(f.ecs,rotor,f.ids.load2d,&load)==e::ECS_OK,"exact queued impulse");
    steps2(w,1);auto v=velocity2(f,rotor);check(fabsf(v.linear.x-2)<.0001f&&fabsf(v.angular-1)<.0001f,"actual mass/inertia impulse");
    const auto consumed=static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,rotor,f.ids.load2d));
    check(consumed&&consumed->impulse.x==0&&consumed->angular_impulse==0,"load consumed once");
    const auto start=pose(f,rotor);
    load.force.x=cfg.limits.max_force+1;check(e::ecs_set(f.ecs,rotor,f.ids.load2d,&load)==e::ECS_OK,"invalid load author");
    check(p::physics2d_step(w).status==p::PhysicsStatus::invalid_load&&pose(f,rotor).translation.x==start.translation.x&&
        static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,rotor,f.ids.load2d))->impulse.x==4,"invalid load preserves state and queue");
    load={};check(e::ecs_set(f.ecs,rotor,f.ids.load2d,&load)==e::ECS_OK,"clear invalid load");
    auto tilt=pose(f,rotor);tilt.rotation.x=.1f;
    check(e::ecs_set(f.ecs,rotor,f.scene.local,&tilt)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_transform,"reject nonplanar root");
    auto scaled=start;scaled.scale.x=2;
    check(e::ecs_set(f.ecs,rotor,f.scene.local,&scaled)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_transform,"reject scaled 2D root");
    check(e::ecs_set(f.ecs,rotor,f.scene.local,&start)==e::ECS_OK,"restore planar unscaled transform");
    const s::Parent linked{mover},root{};
    check(e::ecs_set(f.ecs,rotor,f.scene.parent,&linked)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_transform,"reject parented physical root");
    check(e::ecs_set(f.ecs,rotor,f.scene.parent,&root)==e::ECS_OK,"restore root");
    steps2(w,59);v=velocity2(f,rotor);
    const auto cur=pose(f,rotor),k=pose(f,mover);
    check(fabsf(v.linear.x-2)<.0001f&&fabsf(v.angular-1)<.0001f&&fabsf(cur.translation.x-2)<.001f&&cur.translation.z==33&&
        fabsf(cur.rotation.z-sinf(.5f))<.001f,"real integration and once-only impulse");
    check(fabsf(k.translation.x+3)<.001f&&fabsf(k.rotation.z-sinf(.25f))<.001f&&k.translation.z==2,"kinematic native velocity-driven motion");
    load.force={12,0};load.torque=.75f;
    check(e::ecs_set(f.ecs,rotor,f.ids.load2d,&load)==e::ECS_OK,"force torque");
    steps2(w,1);v=velocity2(f,rotor);check(fabsf(v.linear.x-2.1f)<.001f&&fabsf(v.angular-1.05f)<.001f,"native one-tick force and torque");
    steps2(w,1);check(fabsf(velocity2(f,rotor).linear.x-2.1f)<.001f,"no repeated force");
    const auto before=pose(f,rotor);p::Load2D forbidden{};forbidden.impulse.x=1;
    check(e::ecs_add(f.ecs,mover,f.ids.load2d,&forbidden)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_load&&
        pose(f,rotor).translation.x==before.translation.x,"kinematic load rejects entire tick");
    printf("Box2D native linear velocity %.5f angular %.5f; force/torque and kinematic integration\n",double(v.linear.x),double(v.angular));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
bool reject_second_output(void *ctx,uint32_t slot,p::BodyState2D *out){
    if(!p::box2d_backend().read(ctx,slot,out))return false;
    if(slot==1)out->pose.position.x=NAN;
    return true;
}
uint32_t changed_mask{};
float angle_after_write{};
bool observe_write(void *ctx,uint32_t slot,const p::BodyState2D &state,uint32_t changes){
    if(!p::box2d_backend().write(ctx,slot,state,changes))return false;
    p::BodyState2D native{};if(!p::box2d_backend().read(ctx,slot,&native))return false;
    changed_mask=changes;angle_after_write=native.pose.angle;return true;
}
void native_rotation_and_kinematic_contact(){
    auto f=fixture();auto cfg=config2(3);cfg.gravity={};
    const auto rotor=spawn2(f,body(p::Motion2D::dynamic_body,32768,32768),circle(.4f),{0,6},1,0,{{0,0},2});
    const auto mover=spawn2(f,body(p::Motion2D::kinematic_body),rectangle({.5f,.5f}),{-2,0},1,0,{{2,0},0});
    const auto pushed=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,0});
    auto backend=p::box2d_backend();backend.write=observe_write;changed_mask=0;angle_after_write=0;
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"native kinematic push and unwrapped angle fixture");
    steps2(w,60);
    check(pose(f,pushed).translation.x>.5f&&velocity2(f,pushed).linear.x>1&&fabsf(pose(f,mover).translation.x)<.01f,"native kinematic body pushes actual dynamic circle");
    steps2(w,180);
    const auto prior=pose(f,rotor);check(fabsf(prior.rotation.z-sinf(4))<.002f,"real native spin beyond one turn");
    check(ray2(w,{0,8},{0,4},32768,32768).entity==rotor&&!ray2(w,{0,8},{0,4},1,1).hit,"native highest supported filter bit");
    auto v=velocity2(f,rotor);v.linear.x=1;
    check(e::ecs_set(f.ecs,rotor,f.ids.velocity2d,&v)==e::ECS_OK,"author velocity only");steps2(w,1);
    check(changed_mask==p::physics2d_write_velocity&&angle_after_write>7.9f&&
        fabsf(pose(f,rotor).rotation.z-sinf(4+1.f/60))<.003f,"velocity edit does not rewrap native angle");
    printf("Box2D native angle after velocity-only edit %.5f rad; actual kinematic push\n",double(angle_after_write));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void capacity_and_fault(){
    auto f=fixture();auto cfg=config2(2);cfg.gravity={};
    const auto a=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{0,0}),b=spawn2(f,body(p::Motion2D::dynamic_body),rectangle({.3f,.3f}),{2,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"capacity world");steps2(w,1);
    const auto extra=spawn2(f,body(p::Motion2D::static_body),circle(.3f),{5,0});
    check(p::physics2d_step(w).status==p::PhysicsStatus::capacity&&p::physics2d_stats(w).bodies==2&&!ray2(w,{5,3},{5,-3}).hit,"capacity fails before native mutation");
    check(e::ecs_remove(f.ecs,a,f.ids.body2d)==e::ECS_OK,"remove body not entity");steps2(w,1);
    check(p::physics2d_stats(w).bodies==2&&e::ecs_alive(f.ecs,a)&&ray2(w,{5,3},{5,-3}).entity==extra,"capacity reclaimed");
    p::physics2d_destroy(w);check(e::ecs_despawn(f.ecs,extra)==e::ECS_OK,"remove extra");
    const auto restored=body(p::Motion2D::dynamic_body);check(e::ecs_add(f.ecs,a,f.ids.body2d,&restored)==e::ECS_OK,"restore dynamic body");
    p::Load2D load{};load.impulse.x=1;check(e::ecs_add(f.ecs,a,f.ids.load2d,&load)==e::ECS_OK,"queued load before failure");
    const auto before_a=pose(f,a),before_b=pose(f,b);
    auto fault=p::box2d_backend();fault.read=reject_second_output;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,fault);check(w,"actual native fault injection world");
    check(p::physics2d_step(w).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&
        pose(f,a).translation.x==before_a.translation.x&&pose(f,b).translation.x==before_b.translation.x&&
        static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,a,f.ids.load2d))->impulse.x==1&&
        p::physics2d_step(w).status==p::PhysicsStatus::faulted,"failed native output never partially publishes state/consumes load");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void optional_capabilities(){
    auto f=fixture();auto cfg=config2(1);cfg.gravity={};
    const auto actor=spawn2(f,body(p::Motion2D::dynamic_body),circle(.4f),{0,0});
    auto native=p::box2d_backend();auto bad=native;--bad.version;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,cfg,bad),"reject incompatible native backend ABI");
    native.capabilities=0;native.raycast=nullptr;native.contacts=nullptr;native.apply_load=nullptr;
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native);check(w,"actual native solver without optional callbacks");steps2(w,1);
    p::PhysicsHit2D hit{};uint32_t visits=0;
    check(p::physics2d_capabilities(w)==0&&p::physics2d_raycast(w,{{0,2},{0,-2},1,1},&hit).status==p::PhysicsStatus::unsupported&&
        p::physics2d_visit_contacts(w,one_touch,&visits).status==p::PhysicsStatus::unsupported,"missing query capabilities explicit");
    const auto prior=pose(f,actor);p::Load2D load{};load.impulse.x=2;
    check(e::ecs_add(f.ecs,actor,f.ids.load2d,&load)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::unsupported&&
        pose(f,actor).translation.x==prior.translation.x&&static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,actor,f.ids.load2d))->impulse.x==2,
        "missing load capability rejects before native step and preserves queued load");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void authority_and_bounds(){
    auto f=fixture();auto cfg=config2(2);cfg.gravity={};
    const auto a=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,0});
    auto wrong=cfg;wrong.limits.max_linear_speed=1000;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,wrong,p::box2d_backend()),"reject native clamped authored velocity bound");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"authority world");
    const auto b3=body(p::Motion3D::dynamic_body);check(e::ecs_add(f.ecs,a,f.ids.body,&b3)==e::ECS_OK,"add conflicting 3D authority");
    check(p::physics2d_step(w).status==p::PhysicsStatus::conflicting_body&&!p::physics2d_stats(w).bodies,"reject dual body before native creation");
#if defined(VEINGINE_PHYSICS_HAS_BULLET)
    auto *three=p::physics_create(f.ecs,f.scene,f.ids,config(2),p::bullet_backend());check(three,"coexisting 3D world registration");
    check(p::physics_step(three).status==p::PhysicsStatus::conflicting_body&&!p::physics_stats(three).bodies,"3D preflight also rejects dual authority");
    p::physics_destroy(three);
#endif
    check(e::ecs_remove(f.ecs,a,f.ids.body)==e::ECS_OK&&e::ecs_add(f.ecs,a,f.ids.compound_child,nullptr)==e::ECS_OK,"attach conflicting compound marker");
    check(p::physics2d_step(w).status==p::PhysicsStatus::conflicting_body,"reject shared 3D collider child authority");
    check(e::ecs_remove(f.ecs,a,f.ids.compound_child)==e::ECS_OK,"remove marker");steps2(w,1);
#if defined(VEINGINE_PHYSICS_HAS_BULLET)
    auto cfg3=config(2);cfg3.gravity={};
    const auto other=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{4,0,9});
    const p::Velocity3D v3{{1,0,0},{}};const p::Velocity2D v2{{1,0},0};
    check(e::ecs_set(f.ecs,other,f.ids.velocity,&v3)==e::ECS_OK&&e::ecs_set(f.ecs,a,f.ids.velocity2d,&v2)==e::ECS_OK,"author independent dimensional velocities");
    three=p::physics_create(f.ecs,f.scene,f.ids,cfg3,p::bullet_backend());check(three,"disjoint native worlds in the same scene");
    for(uint32_t i=0;i<60;++i){steps2(w,1);steps(three,1);}
    check(fabsf(pose(f,a).translation.x-1)<.01f&&pose(f,a).translation.z==7&&fabsf(pose(f,other).translation.x-5)<.01f&&
        pose(f,other).translation.z==9&&ray2(w,{1,2},{1,-2}).entity==a&&ray(three,{5,2,9},{5,-2,9}).entity==other,
        "both actual native worlds advance only their own ECS body sets");
    p::physics_destroy(three);
#endif
    auto bad=body(p::Motion2D::dynamic_body);bad.group=65536;
    check(e::ecs_set(f.ecs,a,f.ids.body2d,&bad)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_body&&
        p::physics2d_stats(w).bodies==1,"16-bit filter fails before mutation");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){real_geometry_and_wake();loads_kinematic_and_atomic();native_rotation_and_kinematic_contact();capacity_and_fault();optional_capabilities();authority_and_bounds();puts("Physics2D native tests PASS");}
