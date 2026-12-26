#include "mesh_test_fixture.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::Sweep3D cast(p::Collider3D shape,s::Vec3 from,s::Vec3 to){return {shape,from,to,{0,0,0,1},1,1};}
p::PhysicsHit3D sweep(p::PhysicsWorld *w,const p::Sweep3D &q,e::EcsEntity ignore={}){
    p::PhysicsHit3D h{};check(p::physics_sweep(w,q,&h,ignore).status==p::PhysicsStatus::ok,"real native sweep");return h;
}
void primitive_sweeps(){
    auto f=fixture();auto cfg=config(4);cfg.gravity={};
    const auto wall=spawn(f,body(p::Motion3D::static_body),box({.1f,.5f,.5f}),{0,0,0});
    const auto sensor=spawn(f,body(p::Motion3D::static_body),box({.1f,.5f,.5f}),{-1.5f,0,0});
    check(e::ecs_add(f.ecs,sensor,f.ids.sensor,nullptr)==e::ECS_OK,"actual sensor");
    const auto filtered=spawn(f,body(p::Motion3D::static_body,2,2),box({.1f,.5f,.5f}),{-2,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"native sweep world");steps(w,1);
    auto q=cast(sphere(.2f),{-3,0,0},{3,0,0});
    const auto ball=sweep(w,q);
    check(ball.hit&&ball.entity==wall&&!ball.sensor&&fabsf(ball.fraction-.45f)<.005f&&fabsf(ball.position.x+.1f)<.01f&&ball.normal.x<-.98f,"sphere sweep exact target point and normal");
    check(ray(w,{-3,.65f,0},{3,.65f,0}).hit==false,"point ray misses thin wall edge");
    q.from.y=q.to.y=.65f;const auto grazing=sweep(w,q);
    check(grazing.hit&&grazing.entity==wall&&grazing.fraction>.44f&&grazing.fraction<.49f&&grazing.normal.y>.4f,"actual swept sphere catches curved edge, ray misses");
    q.from.y=q.to.y=.75f;check(!sweep(w,q).hit,"sphere beyond actual wall geometry misses");
    q.from.y=q.to.y=0;q.sensors=p::SensorRayMode::include;
    auto h=sweep(w,q);check(h.hit&&h.entity==sensor&&h.sensor&&fabsf(h.fraction-.2f)<.005f,"nearest enabled sensor geometry");
    q.sensors=p::SensorRayMode::only;check(sweep(w,q).entity==sensor&&!sweep(w,q,sensor).hit,"sensor-only and exact ignored body");
    q.sensors=p::SensorRayMode::include;check(sweep(w,q,sensor).entity==wall,"ignore exact sensor, find real wall");
    q.group=q.mask=2;h=sweep(w,q);check(h.hit&&h.entity==filtered,"bilateral group/mask");
    q.group=q.mask=1;q.sensors=p::SensorRayMode::exclude;
    auto b=cast(box({.4f,.1f,.1f}),{-3,0,0},{3,0,0});
    const auto long_box=sweep(w,b);b.rotation={0,0,.70710678f,.70710678f};const auto rotated=sweep(w,b);
    check(long_box.hit&&rotated.hit&&long_box.entity==wall&&rotated.entity==wall&&fabsf(long_box.fraction-2.5f/6)<.005f&&fabsf(rotated.fraction-2.8f/6)<.005f,"actual fixed-orientation box support differs by rotation");
    auto capsule=cast({p::Shape3D::capsule_y,{.2f,.4f,0},0},{-3,0,0},{3,0,0});
    const auto vertical=sweep(w,capsule);capsule.rotation={0,0,.70710678f,.70710678f};const auto horizontal=sweep(w,capsule);
    check(vertical.hit&&horizontal.hit&&fabsf(vertical.fraction-.45f)<.005f&&fabsf(horizontal.fraction-2.3f/6)<.008f,"actual capsule radius and half cylinder height");
    printf("Sweeps: sphere %.5f, curved edge %.5f, oriented boxes %.5f/%.5f, capsules %.5f/%.5f\n",double(ball.fraction),double(grazing.fraction),double(long_box.fraction),double(rotated.fraction),double(vertical.fraction),double(horizontal.fraction));
    p::PhysicsHit3D untouched{wall,.8f,{}, {},true,false};
    auto invalid=q;invalid.shape.dimensions.x=-1;
    check(p::physics_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid&&untouched.fraction==.8f,"invalid shape preserves caller result");
    invalid=q;invalid.from=invalid.to;check(p::physics_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"zero translation rejected");
    invalid=q;invalid.from={};invalid.to={1e-30f,0,0};check(p::physics_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"underflow direction rejected before native normalization");
    check(p::physics_raycast(w,{{},{1e-30f,0,0},1,1},&untouched).status==p::PhysicsStatus::invalid,"ray shares representable direction validation");
    invalid=q;invalid.rotation={};invalid.rotation.w=0;check(p::physics_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"zero quaternion rejected");
    invalid=q;invalid.sensors=p::SensorRayMode(255);check(p::physics_sweep(w,invalid,&untouched).status==p::PhysicsStatus::invalid,"invalid sensor mode");
    invalid=q;invalid.shape={p::Shape3D::compound,{},0};check(p::physics_sweep(w,invalid,&untouched).status==p::PhysicsStatus::unsupported,"no fabricated compound cast source");
    q.mask=0;check(!sweep(w,q).hit,"explicit empty mask");q.mask=1;
    check(e::ecs_despawn(f.ecs,wall)==e::ECS_OK,"remove body before native synchronization");
    check(p::physics_sweep(w,q,&untouched).status==p::PhysicsStatus::stale&&untouched.fraction==.8f,"stale actual target fails closed");
    check(p::physics_sweep(w,q,&untouched,wall).status==p::PhysicsStatus::stale,"stale ignored entity rejected");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void moving_target_and_gap(){
    auto f=fixture();auto cfg=config(2);cfg.gravity={};cfg.compounds={1,2,2};
    const auto root=spawn(f,body(p::Motion3D::static_body),{p::Shape3D::compound,{},0},{0,0,0});
    for(uint32_t i=0;i<2;++i){
        e::EcsEntity child{};check(e::ecs_spawn(f.ecs,{&f.ids.compound_child,1},&child)==e::ECS_OK,"actual compound child");
        auto shape=box({.6f,.6f,.6f});s::Transform local{};local.translation.x=i?2.f:-2.f;const s::Parent parent{root};
        check(e::ecs_set(f.ecs,child,f.ids.collider,&shape)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.scene.local,&local)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.scene.parent,&parent)==e::ECS_OK,"author separate child geometry");
    }
    const auto moving=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-2,2,4});
    const p::Velocity3D v{{120,0,0},{}};check(e::ecs_set(f.ecs,moving,f.ids.velocity,&v)==e::ECS_OK,"actual fast dynamic");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"native compound target");steps(w,1);
    const auto final=pose(f,moving);check(fabsf(final.translation.x)<.002f,"committed native target moved");
    auto q=cast(sphere(.2f),{0,4,0},{0,-4,0});check(!sweep(w,q).hit,"native compound gap not its AABB");
    q.from.x=q.to.x=-2;auto h=sweep(w,q);check(h.hit&&h.entity==root&&fabsf(h.position.y-.6f)<.02f,"native actual compound child sweep");
    q=cast(sphere(.2f),{0,5,4},{0,-1,4});h=sweep(w,q);check(h.hit&&h.entity==moving&&fabsf(h.position.y-2.3f)<.02f,"fixed tick commits moving target query bounds");
    const auto before=pose(f,moving);const auto speed=velocity(f,moving);
    const auto again=sweep(w,q);check(again.entity==moving&&again.fraction==h.fraction&&pose(f,moving).translation.x==before.translation.x&&velocity(f,moving).linear.x==speed.linear.x,"read repeatable, no ECS motion");
    check(ray(w,{0,5,4},{0,-1,4}).entity==moving,"ray shares final pose bounds");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void query_independent_tick(){
    auto a=fixture(),b=fixture();auto cfg=config(2);cfg.gravity={};cfg.max_contact_pairs=1;
    auto setup=[](Fixture &f){
        spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{0,0,0});
        const auto ent=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
        const p::Ccd3D ccd{.1f,.15f};const p::Velocity3D v{{120,0,0},{}};
        check(e::ecs_add(f.ecs,ent,f.ids.ccd,&ccd)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.velocity,&v)==e::ECS_OK,"same actual fixture");
        return ent;
    };
    const auto ea=setup(a),eb=setup(b);auto *wa=p::physics_create(a.ecs,a.scene,a.ids,cfg,p::bullet_backend());auto *wb=p::physics_create(b.ecs,b.scene,b.ids,cfg,p::bullet_backend());
    check(wa&&wb,"two independent native worlds");
    const auto q=cast(sphere(.1f),{-3,0,0},{3,0,0});
    for(uint32_t i=0;i<8;++i){
        steps(wa,1);steps(wb,1);(void)sweep(wb,q);(void)ray(wb,{-3,0,0},{3,0,0});
        const auto pa=pose(a,ea),pb=pose(b,eb);const auto va=velocity(a,ea),vb=velocity(b,eb);
        check(pa.translation.x==pb.translation.x&&pa.translation.y==pb.translation.y&&pa.translation.z==pb.translation.z&&
            va.linear.x==vb.linear.x&&va.linear.y==vb.linear.y&&va.linear.z==vb.linear.z&&
            p::physics_stats(wa).contact_pairs==p::physics_stats(wb).contact_pairs,"query schedule cannot change this native trajectory and committed contact history");
    }
    p::physics_destroy(wa);p::physics_destroy(wb);e::ecs_destroy(a.ecs);e::ecs_destroy(b.ecs);
}
void native_mesh_and_optional(){
    auto f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 0 0\nv 0 0 3\nv 3 0 0\nf 1 2 3\n";
    const auto handle=request_mesh(as,"sweep-triangle.obj",mesh,sizeof(mesh)-1);
    const auto surface=spawn_mesh(f,source("sweep-triangle.obj",handle),{p::Shape3D::triangle_mesh,{},0},{});
    auto cfg=mesh_config(as,1,1,1);auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual AssetServer triangle sweep");steps(w,1);
    auto q=cast(sphere(.2f),{.5f,2,.5f},{.5f,-2,.5f});
    auto h=sweep(w,q);check(h.hit&&h.entity==surface&&fabsf(h.fraction-.45f)<.01f&&fabsf(h.position.y)<.01f,"native triangle geometry TOI");
    q.from.x=q.to.x=q.from.z=q.to.z=2.6f;check(!sweep(w,q).hit,"triangle enclosing AABB gap");
    p::physics_destroy(w);
    auto backend=p::bullet_backend();backend.capabilities&=~p::physics_sweeps;backend.sweep=nullptr;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"optional absent sweep capability");steps(w,1);
    check(p::physics_sweep(w,q,&h).status==p::PhysicsStatus::unsupported,"unsupported sweep fails closed");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);check(a::asset_release(as.server,handle)==a::ASSET_OK,"release source");a::asset_server_destroy(as.server);
}
}
int main(){primitive_sweeps();moving_target_and_gap();query_independent_tick();native_mesh_and_optional();puts("Native primitive sweep geometry, filters, stale handling and committed poses PASS");}
