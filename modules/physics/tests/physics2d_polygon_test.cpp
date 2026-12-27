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
p::Collider2D polygon_shape(){return {p::Shape2D::polygon,{}};}
p::Polygon2D triangle(){return {3,{{0,0},{2,0},{0,1}}};}
p::Polygon2D square(float h){return {4,{{-h,-h},{h,-h},{h,h},{-h,h}}};}
p::PhysicsConfig2D poly_config(uint32_t bodies,uint32_t polygons){
    auto c=substep_solver()?config2_v3(bodies):config2(bodies);c.max_polygons=polygons;return c;
}
void author(Fixture &f,e::EcsEntity ent,const p::Polygon2D &poly){
    check(e::ecs_add(f.ecs,ent,f.ids.polygon2d,&poly)==e::ECS_OK,"authored sparse polygon payload");
}
e::EcsEntity spawn_polygon(Fixture &f,const p::RigidBody2D &body,const p::Polygon2D &poly,p::Vec2 at,float angle=0,p::Velocity2D v={}){
    const auto ent=spawn2(f,body,polygon_shape(),at,7,angle,v);author(f,ent,poly);return ent;
}
e::EcsEntity polygon_child(Fixture &f,e::EcsEntity root,const p::Polygon2D &poly,p::Vec2 at,float angle=0){
    e::EcsEntity ent{};check(e::ecs_spawn(f.ecs,{&f.ids.compound_child2d,1},&ent)==e::ECS_OK,"actual fixture child");
    const auto shape=polygon_shape();const s::Transform local{{at.x,at.y,0},{0,0,sinf(angle*.5f),cosf(angle*.5f)},{1,1,1}};
    const s::Parent parent{root};
    check(e::ecs_set(f.ecs,ent,f.ids.collider2d,&shape)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.scene.local,&local)==e::ECS_OK&&
        e::ecs_set(f.ecs,ent,f.scene.parent,&parent)==e::ECS_OK,"actual local fixture parent/pose");
    author(f,ent,poly);check(!e::ecs_has(f.ecs,ent,f.ids.body2d)&&!e::ecs_has(f.ecs,ent,f.ids.velocity2d),"polygon fixture no independent body");
    return ent;
}
struct Probe {uint32_t adds{},compounds{};bool reject{};float angle{};} probe;
bool actual_add(void *ctx,uint32_t slot,const p::RigidBody2D &body,const p::BodyState2D &state,const p::Polygon2D &polygon,bool sensor){
    ++probe.adds;probe.angle=state.pose.angle;return !probe.reject&&native_backend().add_polygon(ctx,slot,body,state,polygon,sensor);
}
bool actual_compound(void *ctx,uint32_t slot,const p::RigidBody2D &body,const p::BodyState2D &state,const p::BackendCompoundChild2D *children,uint32_t n,bool sensor){
    ++probe.compounds;
    for(uint32_t i=0;i<n;++i)if(children[i].collider.shape==p::Shape2D::polygon)check(children[i].polygon,"borrow exact validated polygon to native call");
    return !probe.reject&&native_backend().add_compound(ctx,slot,body,state,children,n,sensor);
}
p::Backend2D backend(){probe={};auto result=native_backend();result.add_polygon=actual_add;if(result.add_compound)result.add_compound=actual_compound;return result;}
void schema_and_degeneracy(){
    const auto t=triangle();check(p::polygon2d_valid(t)&&!p::polygon2d_valid({}),"strict valid geometry and empty invalid");
    p::Polygon2D clockwise{3,{{0,0},{0,1},{2,0}}};
    p::Polygon2D concave{5,{{0,0},{2,0},{.5f,.5f},{2,2},{0,2}}};
    p::Polygon2D duplicate{4,{{0,0},{2,0},{2,0},{0,1}}};
    p::Polygon2D crossing{4,{{0,0},{2,2},{0,2},{2,0}}};
    p::Polygon2D flat{4,{{0,0},{1,0},{2,0},{0,1}}};
    p::Polygon2D near{3,{{0,0},{2,0},{1,.00000001f}}};
    p::Polygon2D tail=t;tail.vertices[7].x=1;
    p::Polygon2D huge{3,{{0,0},{3e30f,0},{0,3e30f}}};
    p::Polygon2D nan=t;nan.vertices[1].x=NAN;
    p::Polygon2D over=t;over.count=p::polygon2d_vertex_limit+1;
    const p::Polygon2D invalid[]{clockwise,concave,duplicate,crossing,flat,near,tail,huge,nan,over};
    for(const auto &bad:invalid)check(!p::polygon2d_valid(bad),"invalid polygon author rejected, not silently hulled");
}
void shape_contacts_and_mass(){
    auto f=fixture();auto cfg=poly_config(3,2);
    const auto floor=spawn2(f,body(p::Motion2D::static_body),rectangle({6,.5f}),{0,-.5f});
    const auto resting=spawn_polygon(f,body(p::Motion2D::dynamic_body),triangle(),{-2,3});
    const auto fixed=spawn_polygon(f,body(p::Motion2D::static_body),triangle(),{2,2});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual native polygon world");
    steps2(w,180);
    const auto hit=ray2(w,{3,4},{3,1});
    check(hit.entity==fixed&&fabsf(hit.position.y-2.5f)<.002f&&hit.normal.y>.89f&&hit.normal.x>.44f&&
        fabsf(pose(f,resting).translation.y)<.04f&&p::physics2d_stats(w).polygons==2&&probe.adds==2,"actual sloped triangle ray and native dynamic polygon contact");
    const auto void_hit=ray2(w,{3.7f,3.8f},{3.99f,3.8f});
    check(!void_hit.hit,"actual triangle misses empty AABB corner");
    check(ray2(w,{-5,1},{-5,-1}).entity==floor,"actual floor remains native");
    printf("2D polygon triangle ray y=%.5fm, dynamic base y=%.5fm\n",double(hit.position.y),double(pose(f,resting).translation.y));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();cfg=poly_config(1,1);cfg.gravity={};
    auto b=body(p::Motion2D::dynamic_body);b.mass=6;
    const auto actor=spawn_polygon(f,b,triangle(),{});
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"true native triangle mass world");
    const p::Load2D load{{},{6,0},0,5.f/3};
    check(e::ecs_add(f.ecs,actor,f.ids.load2d,&load)==e::ECS_OK,"actual central and angular impulse");steps2(w,1);
    const auto v=velocity2(f,actor);const auto pose1=pose(f,actor);
    const float dt=float(double(cfg.fixed_step_ns)*1e-9),cx=2.f/3,cy=1.f/3;
    const float x=cx+dt-(cosf(dt)*cx-sinf(dt)*cy),y=cy-(sinf(dt)*cx+cosf(dt)*cy);
    check(fabsf(v.linear.x-1)<.0002f&&fabsf(v.angular-1)<.0003f&&fabsf(pose1.translation.x-x)<.0002f&&
        fabsf(pose1.translation.y-y)<.0002f,"real native area/COM/inertia from authored triangle, not box proxy");
    printf("2D actual triangle mass 6kg, COM=(2/3,1/3) I=5/3: vx=%.5f omega=%.5f\n",double(v.linear.x),double(v.angular));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void exact_cache_and_generation(){
    auto f=fixture();auto cfg=poly_config(2,2);cfg.gravity={};
    const auto a=spawn_polygon(f,body(p::Motion2D::static_body),triangle(),{});
    const auto b=spawn_polygon(f,body(p::Motion2D::static_body),square(.5f),{5,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual polygon cache world");steps2(w,1);
    const auto original=triangle();check(e::ecs_remove(f.ecs,a,f.ids.polygon2d)==e::ECS_OK&&e::ecs_add(f.ecs,a,f.ids.polygon2d,&original)==e::ECS_OK,"actual sparse source reorder");
    steps2(w,1);check(probe.adds==2,"same exact vertex values and generation do not rebuild when sparse order changes");
    check(e::ecs_remove(f.ecs,a,f.ids.polygon2d)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_polygon&&
        ray2(w,{1,2},{1,-2}).entity==a&&probe.adds==2,"later body preflight rejected after staged polygon map, real old geometry remains");
    author(f,a,original);steps2(w,1);check(probe.adds==2&&p::physics2d_stats(w).polygons==2,"restore committed exact polygon lookup across rejected tick, no geometry rebuild");
    auto edit=triangle();edit.vertices[2].y=2;check(e::ecs_set(f.ecs,a,f.ids.polygon2d,&edit)==e::ECS_OK,"authored polygon edit");
    steps2(w,1);check(probe.adds==3&&fabsf(ray2(w,{1,3},{1,-1}).position.y-1)<.002f,"actual enlarged polygon changes ray, other polygon not rebuilt");
    check(e::ecs_despawn(f.ecs,a)==e::ECS_OK,"remove polygon body");steps2(w,1);
    check(p::physics2d_stats(w).polygons==1&&!ray2(w,{1,3},{1,-1}).hit,"retire exact native polygon");
    const auto reused=spawn2(f,body(p::Motion2D::static_body),polygon_shape(),{});
    check(reused.index==a.index&&reused.generation!=a.generation&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_polygon&&
        p::physics2d_stats(w).bodies==1&&ray2(w,{5,2},{5,-2}).entity==b,"reused generation has no stale source or body");
    author(f,reused,original);steps2(w,1);
    check(probe.adds==4&&fabsf(ray2(w,{1,3},{1,-1}).position.y-.5f)<.002f&&p::physics2d_stats(w).polygons==2,"explicit authored new generation restored actual original shape");
    auto regular=square(1);regular.count=8;constexpr float d=.7f;
    regular.vertices[0]={-1,-d};regular.vertices[1]={-d,-1};regular.vertices[2]={d,-1};regular.vertices[3]={1,-d};
    regular.vertices[4]={1,d};regular.vertices[5]={d,1};regular.vertices[6]={-d,1};regular.vertices[7]={-1,d};
    check(p::polygon2d_valid(regular)&&e::ecs_set(f.ecs,reused,f.ids.polygon2d,&regular)==e::ECS_OK,"full native vertex capacity author");
    steps2(w,1);const auto corner=ray2(w,{.9f,2},{.9f,-2});
    check(corner.entity==reused&&fabsf(corner.position.y-.8f)<.002f&&probe.adds==5,"actual 8 vertices preserved, no box enclosure or dropped corner");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void authored_compound(){
    auto f=fixture();auto cfg=poly_config(1,2);cfg.gravity={};cfg.compounds={1,2,2};cfg.limits.max_extent=substep_solver()?100.f:1100000.f;
    const auto root=spawn2(f,body(p::Motion2D::static_body),{p::Shape2D::compound,{}},{});
    const auto left=polygon_child(f,root,triangle(),{-3,0});
    const auto right=polygon_child(f,root,triangle(),{3,0},1.57079632679f);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"native compound polygon fixtures");steps2(w,1);
    const auto ray=ray2(w,{2.5f,3},{2.5f,-1});
    check(ray.entity==root&&fabsf(ray.position.y-1)<.002f&&!ray2(w,{0,3},{0,-1}).hit&&
        p::physics2d_stats(w).bodies==1&&p::physics2d_stats(w).compound_children==2&&p::physics2d_stats(w).polygons==2,"rotated actual triangle fixture and empty root gap");
    steps2(w,4);check(probe.compounds==1,"unchanged polygon fixtures no native rebuild");
    auto edit=triangle();edit.vertices[2].y=2;check(e::ecs_set(f.ecs,left,f.ids.polygon2d,&edit)==e::ECS_OK,"change polygon child only");
    steps2(w,1);check(probe.compounds==2&&fabsf(ray2(w,{-2,3},{-2,-1}).position.y-1)<.002f,"actual compound polygon edit without changing collider dimensions");
    auto t=pose(f,right);t.translation.x=4;t.rotation={0,0,0,1};check(e::ecs_set(f.ecs,right,f.scene.local,&t)==e::ECS_OK,"change local fixture pose");
    steps2(w,1);check(probe.compounds==3&&fabsf(ray2(w,{5,3},{5,-1}).position.y-.5f)<.002f,"local pose edit updates actual native polygon");
    // Authored small shape is valid at origin. v2 large local coordinates
    // collapse float points; v3 native coordinate contract is tighter.
    // Both reject the transformed invalid geometry during core preflight.
    const p::Polygon2D small{3,{{0,0},{.02f,0},{0,.02f}}};
    check(e::ecs_set(f.ecs,right,f.ids.polygon2d,&small)==e::ECS_OK,"small valid shape");
    auto bad=t;bad.translation.x=1000000;check(e::ecs_set(f.ecs,right,f.scene.local,&bad)==e::ECS_OK&&
        p::physics2d_step(w).status==p::PhysicsStatus::invalid_polygon&&probe.compounds==3&&!p::physics2d_stats(w).faulted,
        "transformed float degeneracy preflight preserves previous geometry");
    check(ray2(w,{5,3},{5,-1}).entity==root,"prior native shape retained after rejected transform");
    check(e::ecs_set(f.ecs,right,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,right,f.ids.polygon2d,&edit)==e::ECS_OK,"restore valid authored geometry");
    steps2(w,1);check(probe.compounds==4&&fabsf(ray2(w,{5,3},{5,-1}).position.y-1)<.002f,"valid recovery native fixture");
    check(e::ecs_despawn(f.ecs,root)==e::ECS_OK,"remove root");steps2(w,1);
    check(!p::physics2d_stats(w).bodies&&p::physics2d_stats(w).orphaned_compound_children==2&&p::physics2d_stats(w).polygons==2,"orphan polygon children retained as authored records only");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
struct Pair{uint32_t raw{},begin{},end{};};
bool overlap(void *opaque,const p::PhysicsOverlap2D &){++static_cast<Pair *>(opaque)->raw;return true;}
bool event(void *opaque,const p::PhysicsOverlapEvent2D &x){auto &p=*static_cast<Pair *>(opaque);if(x.phase==veingine::physics::ContactPhase::begin)++p.begin;else if(x.phase==veingine::physics::ContactPhase::end)++p.end;return true;}
void actual_sensor_and_ccd(){
    auto f=fixture();auto cfg=poly_config(2,1);cfg.gravity={};cfg.max_overlap_pairs=1;
    const auto zone=spawn_polygon(f,body(p::Motion2D::static_body),triangle(),{});
    check(e::ecs_add(f.ecs,zone,f.ids.sensor2d,nullptr)==e::ECS_OK,"native polygon sensor");
    const auto actor=spawn2(f,body(p::Motion2D::dynamic_body),circle(.05f),{1.7f,.8f});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"actual unfilled triangle sensor");steps2(w,1);
    Pair pairs{};check(p::physics2d_visit_overlaps(w,overlap,&pairs).status==p::PhysicsStatus::ok&&!pairs.raw,"AABB corner is not actual native overlap");
    auto t=pose(f,actor);t.translation.x=.25f;t.translation.y=.25f;check(e::ecs_set(f.ecs,actor,f.scene.local,&t)==e::ECS_OK,"move inside polygon");
    steps2(w,1);check(p::physics2d_visit_overlaps(w,overlap,&pairs).status==p::PhysicsStatus::ok&&pairs.raw==1&&
        p::physics2d_visit_overlap_events(w,event,&pairs).status==p::PhysicsStatus::ok&&pairs.begin==1,"actual polygon sensor Begin");
    t.translation.x=1.7f;t.translation.y=.8f;check(e::ecs_set(f.ecs,actor,f.scene.local,&t)==e::ECS_OK,"return to empty corner");steps2(w,1);
    check(p::physics2d_visit_overlap_events(w,event,&pairs).status==p::PhysicsStatus::ok&&pairs.end==1,"actual polygon End");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();cfg=poly_config(2,1);cfg.gravity={};
    if(substep_solver())cfg.native_substeps=1;
    auto heavy=body(p::Motion2D::dynamic_body);heavy.mass=100;
    const auto target=spawn2(f,heavy,rectangle({.04f,.6f}),{});
    const auto mover=spawn_polygon(f,body(p::Motion2D::dynamic_body),square(.15f),{-.6f,0},0,{{90,0},0});
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"actual polygon CCD world");steps2(w,1);
    const float control=pose(f,mover).translation.x;
    check(control>.8f&&fabsf(velocity2(f,target).linear.x)<.001f,"real polygon nonbullet tunnels");
    t=pose(f,mover);t.translation.x=-.6f;t.rotation={0,0,0,1};const p::Velocity2D v{{90,0},0};
    check(e::ecs_set(f.ecs,mover,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,mover,f.ids.velocity2d,&v)==e::ECS_OK&&
        e::ecs_add(f.ecs,mover,f.ids.ccd2d,nullptr)==e::ECS_OK,"enable native bullet on actual polygon");
    steps2(w,1);const float enabled=pose(f,mover).translation.x;
    check(enabled<-.08f&&p::physics2d_stats(w).ccd_bodies==1,"native polygon bullet no tunnelling");
    // Native 3.1.1 may stop before its next discrete impulse solve.
    if(substep_solver())steps2(w,1);
    check(velocity2(f,target).linear.x>1,"actual native momentum transfer");
    printf("2D polygon CCD control x=%.5f enabled x=%.5f target vx=%.5f\n",double(control),double(enabled),double(velocity2(f,target).linear.x));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void joint_rebuild(){
    auto f=fixture();auto cfg=poly_config(2,1);cfg.gravity={};cfg.max_constraints=1;cfg.max_constraint_anchor=10;cfg.max_constraint_length=20;cfg.max_constraint_angle=20;
    const auto fixed=spawn2(f,body(p::Motion2D::static_body),circle(.1f),{0,3});
    const auto actor=spawn_polygon(f,body(p::Motion2D::dynamic_body),square(.3f),{},0,{{0,0},2});
    const p::Constraint2D rod{p::ConstraintKind2D::distance,false,false,false,{},{},3};
    const p::ConstraintBodies relation{fixed,actor};e::EcsEntity link{};
    check(e::ecs_spawn(f.ecs,{&f.ids.constraint2d,1},&link)==e::ECS_OK&&e::ecs_set(f.ecs,link,f.ids.constraint2d,&rod)==e::ECS_OK&&
        e::ecs_set(f.ecs,link,f.ids.constraint_bodies,&relation)==e::ECS_OK,"actual polygon body joint");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"native joint/polygon");
    steps2(w,240);const float angle=2*atan2f(pose(f,actor).rotation.z,pose(f,actor).rotation.w);
    check(p::physics2d_stats(w).constraints==1,"native distance constraint exists");
    const auto scaled=square(.4f);check(e::ecs_set(f.ecs,actor,f.ids.polygon2d,&scaled)==e::ECS_OK,"edit polygon with attached native joint");
    steps2(w,30);const auto at=pose(f,actor);
    check(probe.adds==2&&p::physics2d_stats(w).constraints==1&&fabsf(hypotf(at.translation.x,at.translation.y-3)-3)<.03f&&
        fabsf(sinf((probe.angle-angle)*.5f))<.002f,"real native joint retired/recreated and polygon geometry edit preserves winding");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void fail_closed(){
    auto f=fixture();auto cfg=poly_config(2,1);cfg.gravity={};
    const auto root=spawn_polygon(f,body(p::Motion2D::dynamic_body),triangle(),{});
    const auto extra=spawn_polygon(f,body(p::Motion2D::static_body),triangle(),{5,0});
    const p::Load2D load{{},{1,0},0,0};check(e::ecs_add(f.ecs,root,f.ids.load2d,&load)==e::ECS_OK,"pending source load");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend());check(w&&p::physics2d_step(w).status==p::PhysicsStatus::polygon_capacity&&!probe.adds,"polygon authored capacity preflight");
    check(e::ecs_despawn(f.ecs,extra)==e::ECS_OK,"remove excess entity");
    e::EcsEntity prototype{};const auto source=triangle();const auto shape_author=polygon_shape();
    check(e::ecs_spawn(f.ecs,{&f.ids.polygon2d,1},&prototype)==e::ECS_OK&&e::ecs_has(f.ecs,prototype,f.ids.collider2d)&&
        !e::ecs_has(f.ecs,prototype,f.ids.body2d)&&e::ecs_set(f.ecs,prototype,f.ids.polygon2d,&source)==e::ECS_OK&&
        e::ecs_set(f.ecs,prototype,f.ids.collider2d,&shape_author)==e::ECS_OK,"inactive authored prototype requires collider, no body or active capacity");
    const auto bad=triangle();auto degenerate=bad;degenerate.vertices[2]=degenerate.vertices[0];
    check(e::ecs_set(f.ecs,root,f.ids.polygon2d,&degenerate)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_polygon&&!probe.adds,"invalid vertices preflight");
    const p::Polygon2D tiny{3,{{0,0},{.008f,0},{0,.008f}}};
    check(p::polygon2d_valid(tiny)&&e::ecs_set(f.ecs,root,f.ids.polygon2d,&tiny)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_polygon,
        "authored min extent pair separation rejected");
    check(e::ecs_set(f.ecs,root,f.ids.polygon2d,&bad)==e::ECS_OK,"restore source");
    const auto circle_shape=circle(.3f);
    check(e::ecs_set(f.ecs,root,f.ids.collider2d,&circle_shape)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_polygon,"no silent polygon component on primitive");
    const auto shape=polygon_shape();check(e::ecs_set(f.ecs,root,f.ids.collider2d,&shape)==e::ECS_OK,"restore collider");
    check(!probe.adds&&static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,root,f.ids.load2d))->impulse.x==1,"all preflight errors preserve load and native state");
    probe.reject=true;check(p::physics2d_step(w).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&
        pose(f,root).translation.x==0&&static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,root,f.ids.load2d))->impulse.x==1,"native failure preserves committed pose/load");
    p::physics2d_destroy(w);
    auto native=native_backend();native.capabilities&=~p::physics2d_polygons;native.add_polygon=nullptr;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native),"configured polygon requires actual capability");
    cfg.max_polygons=0;w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native);
    check(w&&p::physics2d_step(w).status==p::PhysicsStatus::unsupported,"actual polygon author rejected without capability");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void native_hull_rejection(){
    if(!substep_solver())return;
    auto f=fixture();auto cfg=poly_config(1,1);cfg.gravity={};
    const p::Polygon2D authored{3,{{0,0},{.015f,0},{0,.015f}}};
    check(p::polygon2d_valid(authored),"strict authored convex polygon passes shared schema");
    const auto actor=spawn_polygon(f,body(p::Motion2D::dynamic_body),authored,{2,3});
    const p::Load2D load{{},{1,0},0,0};
    check(e::ecs_add(f.ecs,actor,f.ids.load2d,&load)==e::ECS_OK,"queued load before native hull admission");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native_backend());check(w,"native hull rejection fixture");
    const auto result=p::physics2d_step(w);
    const auto *pending=static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,actor,f.ids.load2d));
    check(result.status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&
        pose(f,actor).translation.x==2&&pose(f,actor).translation.y==3&&pending&&pending->impulse.x==1,
        "actual native welding rejection fails closed without publishing partial ECS pose or consuming load");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}

}
int main(){schema_and_degeneracy();shape_contacts_and_mass();exact_cache_and_generation();if(native_backend().capabilities&p::physics2d_compound)authored_compound();actual_sensor_and_ccd();joint_rebuild();fail_closed();native_hull_rejection();puts("Native 2D actual convex polygon geometry PASS");}
