#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::Backend2D native_backend(){
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    return p::box2d3_backend();
#else
    return p::box2d_backend();
#endif
}
bool substep_solver(){return bool(native_backend().capabilities&p::physics2d_substep_solver);}
p::Collider2D compound(){return {p::Shape2D::compound,{}};}
p::Collider2D edge(float half_length){return {p::Shape2D::edge,{half_length,0}};}
p::PhysicsConfig2D cfg2(uint32_t bodies,uint32_t roots,uint32_t children,uint32_t per){
    auto c=substep_solver()?config2_v3(bodies):config2(bodies);c.compounds={roots,children,per};return c;
}
void parent(Fixture &f,e::EcsEntity child,e::EcsEntity root){
    const s::Parent relation{root};check(e::ecs_set(f.ecs,child,f.scene.parent,&relation)==e::ECS_OK,"explicit generation-qualified relation");
}
e::EcsEntity child(Fixture &f,e::EcsEntity root,p::Collider2D shape,p::Vec2 at,float angle=0,float z=0){
    e::EcsEntity ent{};check(e::ecs_spawn(f.ecs,{&f.ids.compound_child2d,1},&ent)==e::ECS_OK&&
        e::ecs_has(f.ecs,ent,f.ids.collider2d)&&e::ecs_has(f.ecs,ent,f.scene.local)&&e::ecs_has(f.ecs,ent,f.scene.parent)&&
        !e::ecs_has(f.ecs,ent,f.ids.body2d)&&!e::ecs_has(f.ecs,ent,f.ids.velocity2d)&&!e::ecs_has(f.ecs,ent,f.ids.body),"fixture child has no independent body");
    const s::Transform local{{at.x,at.y,z},{0,0,sinf(angle*.5f),cosf(angle*.5f)},{1,1,1}};
    check(e::ecs_set(f.ecs,ent,f.ids.collider2d,&shape)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.scene.local,&local)==e::ECS_OK,"authored local fixture");
    parent(f,ent,root);return ent;
}
struct Probe {uint32_t adds{},last{};float angle{};bool reject{};} probe;
bool actual_add(void *ctx,uint32_t slot,const p::RigidBody2D &b,const p::BodyState2D &s,const p::BackendCompoundChild2D *c,uint32_t count,bool sensor){
    ++probe.adds;probe.last=count;probe.angle=s.pose.angle;
    return !probe.reject&&native_backend().add_compound(ctx,slot,b,s,c,count,sensor);
}
p::Backend2D backend(){probe={};auto result=native_backend();result.add_compound=actual_add;return result;}
struct Pair {e::EcsEntity a{},b{};uint32_t begin{},persist{},end{},raw{};};
bool pair_match(const Pair &t,e::EcsEntity a,e::EcsEntity b){return (a==t.a&&b==t.b)||(a==t.b&&b==t.a);}
bool contact(void *opaque,const p::PhysicsContact2D &c){
    auto &t=*static_cast<Pair *>(opaque);if(pair_match(t,c.a,c.b))++t.raw;return true;
}
bool overlap(void *opaque,const p::PhysicsOverlap2D &c){
    auto &t=*static_cast<Pair *>(opaque);check(pair_match(t,c.a,c.b),"only expected native overlap roots");++t.raw;return true;
}
bool events(void *opaque,const p::PhysicsContactEvent2D &c){
    auto &t=*static_cast<Pair *>(opaque);if(!pair_match(t,c.a,c.b))return true;
    switch(c.phase){case p::ContactPhase::begin:++t.begin;break;case p::ContactPhase::persist:++t.persist;break;case p::ContactPhase::end:++t.end;break;}
    return true;
}
void actual_edge(){
    auto f=fixture();auto cfg=substep_solver()?config2_v3(3):config2(3);cfg.max_contact_pairs=1;
    const auto floor=spawn2(f,body(p::Motion2D::static_body),edge(2),{0,0});
    const auto ball=spawn2(f,body(p::Motion2D::dynamic_body),circle(.3f),{0,3});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"native two-sided edge");
    steps2(w,180);
    const auto top=ray2(w,{1,2},{1,-2}),bottom=ray2(w,{1,-2},{1,2});
    check(top.hit&&top.entity==floor&&fabsf(top.position.y)<.001f&&top.normal.y>.99f&&bottom.entity==floor&&bottom.normal.y<-.99f&&
        !ray2(w,{2.1f,2},{2.1f,-2}).hit&&fabsf(pose(f,ball).translation.y-.3f)<.03f,"actual finite edge geometry, two-sided ray and real collision");
    const auto dynamic=body(p::Motion2D::dynamic_body);check(e::ecs_set(f.ecs,floor,f.ids.body2d,&dynamic)==e::ECS_OK&&
        p::physics2d_step(w).status==p::PhysicsStatus::invalid_body&&p::physics2d_stats(w).bodies==2,"massless standalone dynamic edge rejected before mutation");
    p::physics2d_destroy(w);auto native=native_backend();native.capabilities&=~p::physics2d_edges;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native);check(w&&p::physics2d_step(w).status==p::PhysicsStatus::unsupported,"explicit edge capability");
    printf("2D native two-sided edge: actual resting y=%.5fm, finite ray and normals verified\n",double(pose(f,ball).translation.y));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void actual_geometry_and_lifecycle(){
    auto f=fixture();auto cfg=cfg2(3,1,3,3);cfg.max_contact_pairs=2;
    const auto root=spawn2(f,body(p::Motion2D::static_body),compound(),{0,0});
    const auto left=child(f,root,rectangle({.8f,.3f}),{-2,0});
    const auto right=child(f,root,rectangle({.2f,.7f}),{2,0},1.57079632679f,2);
    const auto ball=spawn2(f,body(p::Motion2D::dynamic_body),circle(.3f),{-2,3});
    const auto gap=spawn2(f,body(p::Motion2D::dynamic_body),circle(.3f),{0,3});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual compound world");
    steps2(w,1);const auto st=p::physics2d_stats(w);
    check(st.bodies==3&&st.compounds==1&&st.compound_children==2&&probe.adds==1&&probe.last==2,"three bodies, not five fixture bodies");
    const auto ray=ray2(w,{2.6f,3},{2.6f,-2});
    check(ray.hit&&ray.entity==root&&fabsf(ray.position.y-.2f)<.02f&&!ray2(w,{.8f,2},{.8f,-2}).hit&&
        !ray2(w,{2.6f,3},{2.6f,-2},2,2).hit,"actual rotated fixture, gap and root mask");
    check(e::ecs_remove(f.ecs,left,f.ids.compound_child2d)==e::ECS_OK&&e::ecs_add(f.ecs,left,f.ids.compound_child2d,nullptr)==e::ECS_OK,"reorder actual sparse child pool");
    steps2(w,180);
    check(fabsf(pose(f,ball).translation.y-.6f)<.03f&&pose(f,gap).translation.y<-10&&probe.adds==1,"native support, actual empty gap, unchanged geometry not rebuilt");
    Pair touches{root,ball};check(p::physics2d_visit_contacts(w,contact,&touches).status==p::PhysicsStatus::ok&&touches.raw,"native compound contact identifies root");
    check(e::ecs_despawn(f.ecs,gap)==e::ECS_OK,"retire falling gap ball");steps2(w,180);
    auto local=pose(f,left);local.translation.y=-2;
    check(e::ecs_set(f.ecs,left,f.scene.local,&local)==e::ECS_OK,"authored local child translation only");
    steps2(w,1);check(probe.adds==2&&velocity2(f,ball).linear.y<-.1f,"root replaced and real sleeping supported body wakes");
    steps2(w,180);check(fabsf(pose(f,ball).translation.y+1.4f)<.03f,"real relocated support");
    check(e::ecs_despawn(f.ecs,left)==e::ECS_OK,"remove child only");steps2(w,1);
    check(p::physics2d_stats(w).compound_children==1&&velocity2(f,ball).linear.y<-.1f&&ray2(w,{2.6f,3},{2.6f,-2}).entity==root,"remaining native geometry unaffected");
    check(e::ecs_despawn(f.ecs,root)==e::ECS_OK,"remove actual root");steps2(w,1);
    check(p::physics2d_stats(w).orphaned_compound_children==1&&!p::physics2d_stats(w).compounds&&!ray2(w,{2.6f,3},{2.6f,-2}).hit,"orphan child has no native fixture");
    const auto replacement=spawn2(f,body(p::Motion2D::static_body),compound(),{8,0});
    const auto other=child(f,replacement,circle(.2f),{});steps2(w,1);
    check(replacement.index==root.index&&replacement.generation!=root.generation&&p::physics2d_stats(w).compound_children==1&&
        p::physics2d_stats(w).orphaned_compound_children==1&&!ray2(w,{10.6f,3},{10.6f,-2}).hit,"exact recycled root cannot inherit stale child");
    parent(f,right,replacement);steps2(w,1);
    check(p::physics2d_stats(w).compound_children==2&&!p::physics2d_stats(w).orphaned_compound_children&&ray2(w,{10.6f,3},{10.6f,-2}).entity==replacement&&
        pose(f,right).translation.z==2&&e::ecs_alive(f.ecs,other),"explicit rebind and local render layer preserved");
    printf("2D actual compound gap, rotated child top %.5fm, support wake, lifecycle and generation rebind PASS\n",double(ray.position.y));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void actual_mass_and_joint(){
    auto f=fixture();auto cfg=cfg2(2,1,2,2);cfg.gravity={};cfg.max_constraints=1;cfg.max_constraint_anchor=10;cfg.max_constraint_length=20;cfg.max_constraint_angle=20;
    auto b=body(p::Motion2D::dynamic_body);b.mass=5;
    const auto root=spawn2(f,b,compound(),{},7,0,{{2,0},1});
    const auto a=child(f,root,circle(.5f),{});const auto right=child(f,root,circle(.25f),{2,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"real compound mass world");
    steps2(w,1);auto t=pose(f,root);auto v=velocity2(f,root);
    // Area ratio 4:1 at x=0,2 -> COM x=.4. Total mass=5.
    // COM inertia = 4*(.5*.5^2+.4^2)+1*(.5*.25^2+1.6^2)=3.73125 kg*m^2.
    check(fabsf(v.linear.x-2)<.0001f&&fabsf(v.linear.y)<.0001f&&fabsf(v.angular-1)<.0001f&&
        fabsf(t.translation.y+.4f*sinf(1.f/60))<.0002f,"native COM velocity preserved and actual body origin rotates around asymmetric COM");
    const p::Load2D load{{},{5,0},0,3.73125f};
    check(e::ecs_add(f.ecs,root,f.ids.load2d,&load)==e::ECS_OK,"actual linear/angular impulse");
    steps2(w,1);v=velocity2(f,root);
    check(fabsf(v.linear.x-3)<.001f&&fabsf(v.angular-2)<.002f,"actual total mass and asymmetric COM inertia");
    printf("2D compound actual COM offset=.4m, impulse gives vx=%.5f omega=%.5f (expected 3/2)\n",double(v.linear.x),double(v.angular));
    auto *hierarchy=s::hierarchy_create(128);check(hierarchy&&s::hierarchy_update(hierarchy,f.ecs,f.scene)==s::HIERARCHY_OK,"actual scene hierarchy after asymmetric native rotation");
    const auto *global=static_cast<const s::GlobalTransform *>(e::ecs_get_const(f.ecs,right,f.scene.global));
    check(global&&global->matrix.values[14]==7,"child inherits real root render layer");
    const float cx=global->matrix.values[12],cy=global->matrix.values[13];
    const auto hit=ray2(w,{cx,cy+1},{cx,cy-1});
    check(hit.entity==root&&fabsf(hit.position.y-cy-.25f)<.002f,"real native fixture matches actual visual-child world transform");
    s::hierarchy_destroy(hierarchy);
    // Attach real distance joint, then edit one child: retained ECS relation,
    // native joint must retire before old body and be recreated.
    const auto fixed=spawn2(f,body(p::Motion2D::static_body),circle(.1f),{0,4});
    auto at=pose(f,root);const p::Constraint2D rod{p::ConstraintKind2D::distance,false,false,false,{},{},hypotf(at.translation.x,at.translation.y-4)};
    const p::ConstraintBodies relation{fixed,root};e::EcsEntity joint{};
    check(e::ecs_spawn(f.ecs,{&f.ids.constraint2d,1},&joint)==e::ECS_OK&&e::ecs_set(f.ecs,joint,f.ids.constraint2d,&rod)==e::ECS_OK&&e::ecs_set(f.ecs,joint,f.ids.constraint_bodies,&relation)==e::ECS_OK,"actual attached rod");
    steps2(w,10);const auto edited=circle(.45f);check(e::ecs_set(f.ecs,a,f.ids.collider2d,&edited)==e::ECS_OK,"change authored fixture shape");
    steps2(w,30);at=pose(f,root);
    check(probe.adds==2&&p::physics2d_stats(w).constraints==1&&fabsf(hypotf(at.translation.x,at.translation.y-4)-rod.length)<.04f,"actual joint retirement/recreate before body replacement");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void actual_compound_overlaps(){
    auto f=fixture();auto cfg=cfg2(2,2,4,2);cfg.gravity={};cfg.max_overlap_pairs=1;
    const auto zone=spawn2(f,body(p::Motion2D::static_body),compound(),{0,0});
    child(f,zone,circle(1),{-.25f,0});child(f,zone,circle(1),{.25f,0});
    check(e::ecs_add(f.ecs,zone,f.ids.sensor2d,nullptr)==e::ECS_OK,"real sensor root");
    const auto actor=spawn2(f,body(p::Motion2D::dynamic_body),compound(),{0,0});
    child(f,actor,circle(.5f),{-.25f,0});child(f,actor,circle(.5f),{.25f,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"real compound overlap world");
    steps2(w,1);Pair p1{zone,actor};
    check(p::physics2d_visit_overlaps(w,overlap,&p1).status==p::PhysicsStatus::ok&&p1.raw==1&&
        p::physics2d_visit_overlap_events(w,events,&p1).status==p::PhysicsStatus::ok&&p1.begin==1&&p::physics2d_stats(w).overlap_pairs==1,"four native overlapping fixture pairs emit one root pair");
    check(e::ecs_add(f.ecs,actor,f.ids.sensor2d,nullptr)==e::ECS_OK,"second actual sensor root");steps2(w,1);
    Pair p2{zone,actor};check(p::physics2d_visit_overlaps(w,overlap,&p2).status==p::PhysicsStatus::ok&&p2.raw==1&&
        p::physics2d_visit_overlap_events(w,events,&p2).status==p::PhysicsStatus::ok&&p2.persist==1,"two compound sensors still one root pair");
    auto at=pose(f,actor);at.translation.x=4;
    check(e::ecs_set(f.ecs,actor,f.scene.local,&at)==e::ECS_OK,"move actual sensor geometry");steps2(w,1);
    Pair p3{zone,actor};check(p::physics2d_visit_overlaps(w,overlap,&p3).status==p::PhysicsStatus::ok&&!p3.raw&&
        p::physics2d_visit_overlap_events(w,events,&p3).status==p::PhysicsStatus::ok&&p3.end==1,"one historical End after real fixture separation");
    check(e::ecs_remove(f.ecs,zone,f.ids.sensor2d)==e::ECS_OK,"remove first sensor and swap dense index");
    at.translation.x=0;check(e::ecs_set(f.ecs,actor,f.scene.local,&at)==e::ECS_OK,"move back");steps2(w,1);
    Pair p4{zone,actor};check(p::physics2d_visit_overlaps(w,overlap,&p4).status==p::PhysicsStatus::ok&&p4.raw==1&&
        p::physics2d_visit_overlap_events(w,events,&p4).status==p::PhysicsStatus::ok&&p4.begin==1&&p::physics2d_stats(w).sensors==1,"real native dense sensor swap and dedup");
    p::PhysicsHit2D hit{};check(p::physics2d_raycast(w,{{0,3},{0,-3},1,1,p::SensorRayMode2D::only},&hit).status==p::PhysicsStatus::ok&&hit.entity==actor&&hit.sensor,"real sensor-only compound ray");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void mixed_edge_and_ccd(){
    auto f=fixture();auto cfg=cfg2(2,1,2,2);
    const auto root=spawn2(f,body(p::Motion2D::static_body),compound(),{0,0});
    child(f,root,edge(.8f),{-2,0});child(f,root,circle(.3f),{2,0});
    const auto ball=spawn2(f,body(p::Motion2D::dynamic_body),circle(.3f),{-2,3});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"actual mixed edge and circle fixtures");
    steps2(w,180);check(fabsf(pose(f,ball).translation.y-.3f)<.03f&&ray2(w,{-1.5f,3},{-1.5f,-3}).entity==root&&
        ray2(w,{2,3},{2,-3}).entity==root&&!ray2(w,{0,3},{0,-3}).hit,"actual edge child contact and circle/gap geometry");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();cfg=cfg2(2,1,2,2);cfg.gravity={};cfg.max_polygons=1;if(substep_solver())cfg.native_substeps=1;
    auto heavy=body(p::Motion2D::dynamic_body);heavy.mass=100;
    const auto target=spawn2(f,heavy,rectangle({.04f,.6f}),{0,0});
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),compound(),{-.6f,0},7,0,{{90,0},0});
    child(f,mover,circle(.15f),{0,-.2f});
    const auto poly=child(f,mover,{p::Shape2D::polygon,{}},{0,.2f});
    const p::Polygon2D square{4,{{-.15f,-.15f},{.15f,-.15f},{.15f,.15f},{-.15f,.15f}}};
    check(e::ecs_add(f.ecs,poly,f.ids.polygon2d,&square)==e::ECS_OK,"actual mixed polygon/circle CCD source");
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"actual multi-fixture CCD world");
    steps2(w,1);const float control=pose(f,mover).translation.x;
    check(control>.8f&&fabsf(velocity2(f,target).linear.x)<.001f,"real native nonbullet compound tunnels");
    auto t=pose(f,mover);t.translation.x=-.6f;t.rotation={0,0,0,1};const p::Velocity2D v{{90,0},0};
    check(e::ecs_set(f.ecs,mover,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,mover,f.ids.velocity2d,&v)==e::ECS_OK&&
        e::ecs_add(f.ecs,mover,f.ids.ccd2d,nullptr)==e::ECS_OK,"enable native bullet on actual multi-fixture root");
    steps2(w,1);const float enabled=pose(f,mover).translation.x;
    check(enabled<-.08f&&p::physics2d_stats(w).ccd_bodies==1,"native bullet protects real compound against dynamic target");
    if(substep_solver())steps2(w,1);
    check(velocity2(f,target).linear.x>1,"actual multi-fixture momentum transfer");
    printf("2D real multi-fixture CCD control x=%.5f enabled x=%.5f target vx=%.5f\n",double(control),double(enabled),double(velocity2(f,target).linear.x));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void winding_after_edit(){
    auto f=fixture();auto cfg=cfg2(1,1,2,2);cfg.gravity={};
    const auto root=spawn2(f,body(p::Motion2D::dynamic_body),compound(),{},7,0,{{},2});
    const auto a=child(f,root,circle(.2f),{-1,0});child(f,root,circle(.2f),{1,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"native rotation winding world");
    steps2(w,240);const auto edited=circle(.25f);check(e::ecs_set(f.ecs,a,f.ids.collider2d,&edited)==e::ECS_OK,"edit fixture after full turns");
    steps2(w,1);check(probe.adds==2&&(substep_solver()?fabsf(sinf((probe.angle-8)*.5f))<.001f:fabsf(probe.angle-8)<.001f),"native unwrapped angle retained across authored geometry edit");
    auto t=pose(f,root);t.rotation={0,0,0,1};
    const auto original=circle(.2f);check(e::ecs_set(f.ecs,root,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,a,f.ids.collider2d,&original)==e::ECS_OK,"explicit owner edit to reset pose");
    steps2(w,1);check(probe.adds==3&&probe.angle==0,"explicit pose edit takes precedence over old native winding");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void validation(){
    auto f=fixture();auto cfg=cfg2(2,1,2,2);cfg.gravity={};
    const auto root=spawn2(f,body(p::Motion2D::dynamic_body),compound(),{0,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"validation world");
    const p::Load2D load{{},{1,0},0,0};check(e::ecs_add(f.ecs,root,f.ids.load2d,&load)==e::ECS_OK,"pending load");
    check(p::physics2d_step(w).status==p::PhysicsStatus::invalid_compound&&!p::physics2d_stats(w).bodies,"empty root rejected");
    const auto a=child(f,root,circle(.3f),{-1,0});
    const auto b=child(f,root,circle(.3f),{1,0});
    const auto extra=child(f,root,circle(.2f),{0,0});
    check(p::physics2d_step(w).status==p::PhysicsStatus::compound_capacity&&!p::physics2d_stats(w).bodies,"capacity before backend mutation");
    check(e::ecs_despawn(f.ecs,extra)==e::ECS_OK,"remove extra child");
    const auto bad=edge(.5f);check(e::ecs_set(f.ecs,a,f.ids.collider2d,&bad)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_compound,"dynamic edge child fails closed");
    const auto good=circle(.3f);check(e::ecs_set(f.ecs,a,f.ids.collider2d,&good)==e::ECS_OK,"restore area fixture");
    check(e::ecs_set(f.ecs,b,f.ids.collider2d,&bad)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_compound,"later dynamic edge also rejected after root group validated");
    check(e::ecs_set(f.ecs,b,f.ids.collider2d,&good)==e::ECS_OK,"restore second area fixture");
    auto t=pose(f,b);t.scale.x=2;check(e::ecs_set(f.ecs,b,f.scene.local,&t)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_compound,"nonunit scale child rejected");
    t.scale.x=1;check(e::ecs_set(f.ecs,b,f.scene.local,&t)==e::ECS_OK,"restore scale");
    check(e::ecs_add(f.ecs,a,f.ids.compound_child,nullptr)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::conflicting_body,"dual-dimensional child tag fails closed");
    check(e::ecs_remove(f.ecs,a,f.ids.compound_child)==e::ECS_OK&&
        static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,root,f.ids.load2d))->impulse.x==1&&!probe.adds,"no native add and queued load retained on invalid preflight");
    probe.reject=true;check(p::physics2d_step(w).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&
        static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,root,f.ids.load2d))->impulse.x==1&&pose(f,root).translation.x==0,"actual backend failure preserves ECS output and load");
    p::physics2d_destroy(w);
    auto native=native_backend();native.add_compound=nullptr;native.capabilities&=~p::physics2d_compound;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native),"configured compound requires explicit native capability");
    cfg.compounds={};w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native);check(w&&p::physics2d_step(w).status==p::PhysicsStatus::unsupported,"unsupported compound root rejected without allocation");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){actual_edge();actual_geometry_and_lifecycle();actual_mass_and_joint();actual_compound_overlaps();mixed_edge_and_ccd();winding_after_edit();validation();puts("Native 2D real edge and multi-fixture compounds PASS");}
