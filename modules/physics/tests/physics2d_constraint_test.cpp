#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::Backend2D backend2(){
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    return p::box2d3_backend();
#else
    return p::box2d_backend();
#endif
}
p::PhysicsConfig2D joints_config(uint32_t bodies,uint32_t joints){
    auto cfg=backend2().capabilities&p::physics2d_substep_solver?config2_v3(bodies):config2(bodies);cfg.max_constraints=joints;cfg.max_constraint_anchor=10;cfg.max_constraint_length=20;cfg.max_constraint_angle=20;return cfg;
}
p::Constraint2D distance(float length){p::Constraint2D p{};p.kind=p::ConstraintKind2D::distance;p.length=length;return p;}
p::Constraint2D hinge(){p::Constraint2D p{};p.kind=p::ConstraintKind2D::revolute;return p;}
e::EcsEntity joint(Fixture &f,e::EcsEntity a,e::EcsEntity b,const p::Constraint2D &parameters){
    e::EcsEntity ent{};check(e::ecs_spawn(f.ecs,{&f.ids.constraint2d,1},&ent)==e::ECS_OK&&
        e::ecs_has(f.ecs,ent,f.ids.constraint_bodies)&&!e::ecs_has(f.ecs,ent,f.ids.body)&&!e::ecs_has(f.ecs,ent,f.ids.body2d),"shared relation required, not phantom body");
    const p::ConstraintBodies relation{a,b};
    check(e::ecs_set(f.ecs,ent,f.ids.constraint2d,&parameters)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.constraint_bodies,&relation)==e::ECS_OK,"author real joint and exact endpoint relation");
    return ent;
}
float angle(Fixture &f,e::EcsEntity ent){const auto q=pose(f,ent).rotation;return 2*atan2f(q.z,q.w);}
p::Vec2 anchor(Fixture &f,e::EcsEntity ent,p::Vec2 local){
    const auto t=pose(f,ent);const float a=angle(f,ent),c=cosf(a),s=sinf(a);
    return {t.translation.x+local.x*c-local.y*s,t.translation.y+local.x*s+local.y*c};
}
float dist(p::Vec2 a,p::Vec2 b){return hypotf(a.x-b.x,a.y-b.y);}
void rigid_distance_and_replacement(){
    auto f=fixture();auto cfg=joints_config(3,1);
    const auto fixed=spawn2(f,body(p::Motion2D::static_body),circle(.2f),{0,3});
    auto bob=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{2.3f,3});
    auto d=distance(2);const auto rod=joint(f,fixed,bob,d);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend2());check(w,"native distance world");steps2(w,120);
    const float len=dist(anchor(f,fixed,{}),anchor(f,bob,{}));
    check(fabsf(len-2)<.02f&&fabsf(pose(f,bob).translation.y-3)>.1f&&p::physics2d_stats(w).constraints==1,"actual swinging rod constrained distance");
    const auto edited=rectangle({.15f,.2f});check(e::ecs_set(f.ecs,bob,f.ids.collider2d,&edited)==e::ECS_OK,"replace actual native body shape with attached joint");
    steps2(w,1);check(p::physics2d_stats(w).constraints==1&&fabsf(dist(anchor(f,fixed,{}),anchor(f,bob,{}))-2)<.03f,"joint retired/recreated before body replacement");
    d.length=1.5f;check(e::ecs_set(f.ecs,rod,f.ids.constraint2d,&d)==e::ECS_OK,"edit actual authored rod length");steps2(w,90);
    check(fabsf(dist(anchor(f,fixed,{}),anchor(f,bob,{}))-1.5f)<.03f,"edited native length");
    const auto old=bob;check(e::ecs_despawn(f.ecs,bob)==e::ECS_OK,"despawn endpoint");steps2(w,1);
    check(!p::physics2d_stats(w).constraints&&p::physics2d_stats(w).orphaned_constraints==1,"deleted generation joint retired, authored relation orphaned");
    bob=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{1.5f,3});check(old.index==bob.index&&old.generation!=bob.generation,"exact recycled ID");
    steps2(w,1);check(!p::physics2d_stats(w).constraints&&p::physics2d_stats(w).orphaned_constraints==1,"reuse cannot implicitly rebind");
    const p::ConstraintBodies related{fixed,bob};check(e::ecs_set(f.ecs,rod,f.ids.constraint_bodies,&related)==e::ECS_OK,"explicit relation binding");
    steps2(w,120);check(p::physics2d_stats(w).constraints==1&&!p::physics2d_stats(w).orphaned_constraints&&fabsf(dist(anchor(f,fixed,{}),anchor(f,bob,{}))-1.5f)<.03f,"explicitly rebound real native rod");
    printf("2D native distance rod %.5fm, reauthored 1.5m, exact generation retirement/rebind\n",double(len));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void native_revolute_motor(){
    auto f=fixture();auto cfg=joints_config(2,1);cfg.gravity={};
    const auto fixed=spawn2(f,body(p::Motion2D::static_body),circle(.2f),{0,0});
    const auto arm=spawn2(f,body(p::Motion2D::dynamic_body),rectangle({.9f,.15f}),{1.2f,0});
    auto v=hinge();v.anchor_a={.2f,0};v.anchor_b={-1,0};v.reference_angle=.2f;v.enable_limit=true;v.lower_angle=-.5f;v.upper_angle=.5f;v.enable_motor=true;v.motor_speed=2;v.max_motor_torque=20;
    const auto hinge_ent=joint(f,fixed,arm,v);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend2());check(w,"real revolute motor");
    steps2(w,120);const float forward=angle(f,arm);
    check(forward>.65f&&forward<.75f&&dist(anchor(f,fixed,v.anchor_a),anchor(f,arm,v.anchor_b))<.025f&&p::physics2d_stats(w).constraints==1,"actual motor hits authored angular limit and holds local anchor");
    v.motor_speed=-2;check(e::ecs_set(f.ecs,hinge_ent,f.ids.constraint2d,&v)==e::ECS_OK,"edit real motor direction");steps2(w,120);
    const float reverse=angle(f,arm);
    check(reverse<-.25f&&reverse>-.35f&&dist(anchor(f,fixed,v.anchor_a),anchor(f,arm,v.anchor_b))<.025f,"native reversed motor hits lower limit, not fake position");
    v.enable_motor=false;v.motor_speed=0;v.max_motor_torque=0;v.enable_limit=false;v.lower_angle=v.upper_angle=0;
    check(e::ecs_set(f.ecs,hinge_ent,f.ids.constraint2d,&v)==e::ECS_OK,"disable motor and limit");steps2(w,1);
    const p::Load2D load{{},{},0,1};check(e::ecs_add(f.ecs,arm,f.ids.load2d,&load)==e::ECS_OK,"native angular impulse");steps2(w,30);
    const float spin=velocity2(f,arm).angular; const float rotated=angle(f,arm);
    printf("2D free hinge angle %.5f, angular velocity %.5f\n",double(rotated),double(spin));
    check(spin>.1f&&rotated>reverse+.1f&&dist(anchor(f,fixed,v.anchor_a),anchor(f,arm,v.anchor_b))<.04f,"unlimited hinge really rotates under impulse");
    printf("2D native motor actual joint angles %.5f/%.5f, local anchor remains coincident\n",double(forward),double(reverse));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
bool overlap(void *opaque,const p::PhysicsOverlap2D &){++*static_cast<uint32_t *>(opaque);return true;}
struct Diff{uint32_t begin{},persist{},end{};};
bool events(void *opaque,const p::PhysicsOverlapEvent2D &ev){auto &d=*static_cast<Diff *>(opaque);switch(ev.phase){case p::ContactPhase::begin:++d.begin;break;case p::ContactPhase::persist:++d.persist;break;case p::ContactPhase::end:++d.end;break;}return true;}
uint32_t pairs(p::PhysicsWorld2D *w){uint32_t n=0;check(p::physics2d_visit_overlaps(w,overlap,&n).status==p::PhysicsStatus::ok,"real sensor overlap");return n;}
Diff history(p::PhysicsWorld2D *w){Diff d{};check(p::physics2d_visit_overlap_events(w,events,&d).status==p::PhysicsStatus::ok,"real overlap history");return d;}
void linked_sensor_collision(){
    auto f=fixture();auto cfg=joints_config(2,2);cfg.gravity={};cfg.max_overlap_pairs=1;
    const auto zone=spawn2(f,body(p::Motion2D::static_body),circle(.5f),{});check(e::ecs_add(f.ecs,zone,f.ids.sensor2d,nullptr)==e::ECS_OK,"actual sensor");
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{.6f,0});
    auto d=distance(.6f);const auto first=joint(f,zone,mover,d),second=joint(f,zone,mover,d);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend2());check(w,"linked native sensor");steps2(w,1);
    check(!pairs(w)&&!history(w).begin&&p::physics2d_stats(w).constraints==2,"native suppresses linked sensor contact");
    check(e::ecs_despawn(f.ecs,first)==e::ECS_OK,"remove one suppressing link");steps2(w,1);
    check(!pairs(w)&&p::physics2d_stats(w).constraints==1,"other link still suppresses");
    d.collide_connected=true;check(e::ecs_set(f.ecs,second,f.ids.constraint2d,&d)==e::ECS_OK,"enable native linked collision");
    steps2(w,1);check(pairs(w)==1&&history(w).begin==1&&p::physics2d_stats(w).constraints==1,"native refilter discovers true existing overlap without moving sensor");
    d.collide_connected=false;check(e::ecs_set(f.ecs,second,f.ids.constraint2d,&d)==e::ECS_OK,"disable again");
    steps2(w,1);check(!pairs(w)&&history(w).end==1,"actual joint filter produces historical end");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
bool raw_contact(void *opaque,const p::BackendContact2D &c){
    check((c.a==0&&c.b==1)||(c.a==1&&c.b==0),"linked pair exact native slots");
    check(c.separation<=0&&c.normal_impulse>=0,"actual final witness");
    ++*static_cast<uint32_t *>(opaque);return true;
}
void native_v3_bounds_and_solid_filter(){
    const auto backend=backend2();auto cfg=joints_config(3,2);cfg.gravity={};cfg.max_contact_pairs=1;
    auto *w=backend.create(cfg);check(w,"native constraint slot world");
    const auto fixed=body(p::Motion2D::static_body),dynamic=body(p::Motion2D::dynamic_body);
    const auto shape=circle(.5f);
    check(backend.add(w,0,fixed,shape,{{{},0},{}},false)&&
          backend.add(w,1,dynamic,shape,{{{.6f,0},0},{}},false)&&
          backend.add(w,2,fixed,shape,{{{5,0},0},{}},false),"admit native joint endpoints");
    auto rod=distance(.6f);
    check(!backend.add_constraint(w,2,0,1,rod)&&!backend.add_constraint(w,0,0,0,rod)&&
          !backend.add_constraint(w,0,0,2,rod),"bounded joint and dynamic endpoint");
    auto bad=distance(.001f);check(!backend.add_constraint(w,0,0,1,bad),"reject native intrinsic clamp");
    bad=hinge();bad.reference_angle=4;
    check(!backend.add_constraint(w,0,0,1,bad),"reject clamped reference angle");
    bad.reference_angle=0;bad.enable_limit=true;bad.lower_angle=-4;
    check(!backend.add_constraint(w,0,0,1,bad),"reject native out-of-range limit");
    check(backend.add_constraint(w,0,0,1,rod)&&backend.add_constraint(w,1,0,1,rod)&&
          !backend.add_constraint(w,0,0,1,rod)&&!backend.remove(w,1),"duplicate and dependent body removal rejected");
    const auto contacts=[&](){uint32_t count=0;check(backend.contacts(w,raw_contact,&count),"native solid contact traversal");return count;};
    check(backend.step(w,.016666667f)&&!contacts(),"native solid suppression");
    check(backend.remove_constraint(w,0)&&!backend.remove_constraint(w,0)&&backend.step(w,.016666667f)&&!contacts(),
          "retire one native joint but remaining suppressor stays");
    // Re-enable collision without teleport/motion from the application.
    // The remaining rigid rod keeps the native shapes in overlap.
    rod.collide_connected=true;
    check(backend.add_constraint(w,0,0,1,rod)&&backend.step(w,.016666667f)&&!contacts(),
          "non-suppressing link does not override another link");
    check(backend.remove_constraint(w,1),"remove last suppressor");
    for(uint32_t i=0;i<10;++i)check(backend.step(w,.016666667f),"solve restored pair");
    check(contacts()>0,"real native contacts restored without endpoint edit");
    check(backend.remove_constraint(w,0)&&backend.remove(w,1)&&
          backend.add(w,1,dynamic,shape,{{{.6f,0},0},{}},false)&&
          backend.add_constraint(w,0,0,1,rod)&&backend.remove_constraint(w,0),
          "native joint generation and endpoint slot reusable");
    check(backend.remove(w,1),"remove reused raw dynamic endpoint");
    check(backend.add(w,1,dynamic,shape,{{{2,0},0},{}},false),"sleeping endpoint fixture");
    for(uint32_t i=0;i<120;++i)check(backend.step(w,.016666667f),"settle unloaded endpoint");
    check(backend.add_constraint(w,0,0,1,distance(1.25f)),"create real rod on sleeping endpoint");
    for(uint32_t i=0;i<120;++i)check(backend.step(w,.016666667f),"wake and solve sleeping endpoint");
    p::BodyState2D state{};
    check(backend.read(w,1,&state)&&fabsf(hypotf(state.pose.position.x,state.pose.position.y)-1.25f)<.02f,
          "actual native sleeping endpoint moves to authored length");
    backend.destroy(w);
}
#endif
bool reject_joint(void *,uint32_t,uint32_t,uint32_t,const p::Constraint2D &){return false;}
void validation_and_fault(){
    auto f=fixture();auto cfg=joints_config(3,1);cfg.gravity={};
    const auto a=spawn2(f,body(p::Motion2D::static_body),circle(.2f),{0,0});
    const auto b=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{1,0});
    const auto c=spawn2(f,body(p::Motion2D::dynamic_body),circle(.2f),{2,0});
    auto d=distance(1);const auto first=joint(f,a,b,d),second=joint(f,b,c,d);
    const p::Load2D pending{{},{.2f,0},0,0};check(e::ecs_add(f.ecs,b,f.ids.load2d,&pending)==e::ECS_OK,"queued load");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend2());check(w,"bounded joint world");
    check(p::physics2d_step(w).status==p::PhysicsStatus::constraint_capacity&&!p::physics2d_stats(w).bodies&&!p::physics2d_stats(w).faulted,"constraint capacity before solver mutation");
    check(e::ecs_despawn(f.ecs,second)==e::ECS_OK,"remove overflow joint");
    auto bad=d;bad.length=.0001f;check(e::ecs_set(f.ecs,first,f.ids.constraint2d,&bad)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_constraint,"intrinsic distance clamp forbidden");
    bad=d;bad.enable_motor=true;check(!p::constraint2d_valid(bad),"distance cannot silently ignore motor fields");
    bad=hinge();bad.enable_limit=true;bad.lower_angle=2;bad.upper_angle=-2;check(!p::constraint2d_valid(bad),"inverted native limits rejected");
    check(e::ecs_set(f.ecs,first,f.ids.constraint2d,&d)==e::ECS_OK,"restore authored joint");
    const p::Constraint3D dual{p::ConstraintKind3D::point,true};
    check(e::ecs_add(f.ecs,first,f.ids.constraint,&dual)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_constraint&&!p::physics2d_stats(w).bodies,"dual-dimensional joint composition fails closed");
    check(e::ecs_remove(f.ecs,first,f.ids.constraint)==e::ECS_OK,"remove incompatible joint descriptor");
    check(static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,b,f.ids.load2d))->impulse.x==.2f,"preflight failures retain load");
    p::physics2d_destroy(w);auto backend=backend2();backend.add_constraint=reject_joint;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"native joint add error fixture");
    check(p::physics2d_step(w).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&pose(f,b).translation.x==1&&
        static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,b,f.ids.load2d))->impulse.x==.2f,"native failure no partial ECS publication");
    p::physics2d_destroy(w);backend=backend2();backend.capabilities&=~p::physics2d_constraints;backend.add_constraint=nullptr;backend.remove_constraint=nullptr;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend),"configured joints require capability");
    e::ecs_destroy(f.ecs);
}
}
int main(){rigid_distance_and_replacement();native_revolute_motor();linked_sensor_collision();validation_and_fault();
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    native_v3_bounds_and_solid_filter();
#endif
    puts("Native 2D distance/revolute joints, exact ECS relations, filters and capacity PASS");}
