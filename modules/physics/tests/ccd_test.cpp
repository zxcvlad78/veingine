#include "mesh_test_fixture.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
void move(Fixture &f,e::EcsEntity entity,s::Vec3 where,s::Vec3 speed){
    auto t=pose(f,entity);t.translation=where;const p::Velocity3D v{speed,{}};
    check(e::ecs_set(f.ecs,entity,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,entity,f.ids.velocity,&v)==e::ECS_OK,"authored motion");
}
void opt_in(Fixture &f,e::EcsEntity entity,const p::Ccd3D &ccd={.1f,.15f}){
    check(e::ecs_add(f.ecs,entity,f.ids.ccd,&ccd)==e::ECS_OK,"actual sparse CCD component");
}
bool contact(void *opaque,const p::PhysicsContact3D &){++*static_cast<uint32_t *>(opaque);return true;}
bool event(void *opaque,const p::PhysicsContactEvent3D &){++*static_cast<uint32_t *>(opaque);return true;}
void native_tunnelling_and_lifecycle(){
    auto f=fixture();auto cfg=config(3);cfg.gravity={};cfg.max_contact_pairs=3;
    const auto wall=spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{0,0,0});
    auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"native CCD optional world");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);const float discrete=pose(f,mover).translation.x;
    check(discrete>.8f&&!p::physics_stats(w).ccd_bodies,"disabled native discrete tunnels through actual thin wall");
    move(f,mover,{-1,0,0},{120,0,0});opt_in(f,mover);steps(w,1);const float continuous=pose(f,mover).translation.x;
    check(continuous<-.1f&&continuous>-.4f&&p::physics_stats(w).ccd_bodies==1,"actual CCD stops/clamps fast translation at thin wall");
    uint32_t points=0,events=0;
    check(p::physics_visit_contacts(w,contact,&points).status==p::PhysicsStatus::ok&&p::physics_visit_contact_events(w,event,&events).status==p::PhysicsStatus::ok&&!points&&!events,"speculative predictive manifolds not published as touching");
    steps(w,2);check(pose(f,mover).translation.x<0,"next ticks do not tunnel");
    const p::Ccd3D high_threshold{2.2f,.15f};check(e::ecs_set(f.ecs,mover,f.ids.ccd,&high_threshold)==e::ECS_OK,"edit actual CCD threshold");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);check(pose(f,mover).translation.x>.8f,"motion below threshold really uses discrete integration");
    const p::Ccd3D small_proxy{.1f,.05f};check(e::ecs_set(f.ecs,mover,f.ids.ccd,&small_proxy)==e::ECS_OK,"edit actual CCD radius");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);const float proxy_stop=pose(f,mover).translation.x;
    check(proxy_stop<-.04f&&proxy_stop>continuous+.04f,"actual smaller swept proxy changes clamping location");
    const p::Ccd3D valid_ccd{.1f,.15f};check(e::ecs_set(f.ecs,mover,f.ids.ccd,&valid_ccd)==e::ECS_OK,"restore CCD");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);check(pose(f,mover).translation.x<-.1f,"edited CCD value goes to same native body");
    check(e::ecs_remove(f.ecs,mover,f.ids.ccd)==e::ECS_OK,"disable authored CCD without body recreation");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);
    check(pose(f,mover).translation.x>.8f&&!p::physics_stats(w).ccd_bodies,"removing tag clears native threshold/radius");
    opt_in(f,mover);move(f,mover,{-1,0,0},{120,0,0});steps(w,1);check(pose(f,mover).translation.x<-.1f,"reenable actual CCD");
    const auto old=mover;check(e::ecs_despawn(f.ecs,mover)==e::ECS_OK,"retire CCD body with predictive contacts");
    mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});
    check(mover.index==old.index&&mover.generation!=old.generation,"recycle exact entity ID");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);check(pose(f,mover).translation.x>.8f&&!p::physics_stats(w).ccd_bodies,"no stale native CCD on reused slot");
    printf("3D native CCD control x=%.5f, enabled x=%.5f, removed/reused pass, wall=%u\n",double(discrete),double(continuous),wall.index);
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void sensor_mask_and_validation(){
    auto f=fixture();auto cfg=config(3);cfg.gravity={};cfg.max_overlap_pairs=3;
    const auto zone=spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{0,0,0});check(e::ecs_add(f.ecs,zone,f.ids.sensor,nullptr)==e::ECS_OK,"actual no-response target");
    const auto filtered=spawn(f,body(p::Motion3D::static_body,2,2),box({.05f,2,2}),{.5f,0,0});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});opt_in(f,mover);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"native CCD respects collision policy");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);uint32_t count=0;
    check(pose(f,mover).translation.x>.8f&&fabsf(velocity(f,mover).linear.x-120)<.002f&&
        p::physics_visit_overlap_events(w,event,&count).status==p::PhysicsStatus::ok&&!count&&e::ecs_alive(f.ecs,filtered),"sensor and filtered wall cannot clamp CCD, no invented swept trigger");
    const auto previous=p::physics_stats(w);const p::Load3D load{{},{},{.1f,0,0},{}};
    check(e::ecs_add(f.ecs,mover,f.ids.load,&load)==e::ECS_OK,"pending load");
    const p::Ccd3D invalid{.1f,.5f};check(e::ecs_set(f.ecs,mover,f.ids.ccd,&invalid)==e::ECS_OK,"oversized authored CCD radius");
    const auto before=pose(f,mover);
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_ccd&&pose(f,mover).translation.x==before.translation.x&&
        p::physics_stats(w).ccd_bodies==previous.ccd_bodies&&static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,mover,f.ids.load))->impulse.x==.1f,"invalid CCD preserves committed pose and pending load");
    const p::Ccd3D unreachable{100,.15f};check(e::ecs_set(f.ecs,mover,f.ids.ccd,&unreachable)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_ccd,"threshold above step speed budget rejected");
    const p::Ccd3D valid{.1f,.15f};check(e::ecs_set(f.ecs,mover,f.ids.ccd,&valid)==e::ECS_OK&&e::ecs_add(f.ecs,mover,f.ids.sensor,nullptr)==e::ECS_OK&&
        p::physics_step(w).status==p::PhysicsStatus::invalid_ccd,"CCD cannot be enabled on non-response mover");
    check(e::ecs_remove(f.ecs,mover,f.ids.sensor)==e::ECS_OK,"restore solid mover");
    opt_in(f,zone);check(p::physics_step(w).status==p::PhysicsStatus::invalid_ccd,"CCD cannot be enabled on static body");
    check(e::ecs_remove(f.ecs,zone,f.ids.ccd)==e::ECS_OK,"remove invalid static CCD");
    check(!p::ccd_valid({NAN,.1f})&&!p::ccd_valid({.1f,INFINITY})&&!p::ccd_valid({0,.1f})&&!p::ccd_valid({1e-40f,.1f}),"schema native bounds reject NaN/Inf/zero/square underflow");
    steps(w,1);check(static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,mover,f.ids.load))->impulse.x==0,"pending load later consumed once");
    p::physics_destroy(w);
    auto backend=p::bullet_backend();backend.capabilities&=~p::physics_ccd;backend.configure_ccd=nullptr;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"optional absent capability");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!p::physics_stats(w).bodies,"unsupported CCD fails before native mutation");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void primitive_ccd_proxies(){
    const p::Collider3D shapes[]{box({.15f,.25f,.3f}),{p::Shape3D::capsule_y,{.15f,.35f,0},0}};
    for(const auto &shape:shapes){
        auto f=fixture();auto cfg=config(2);cfg.gravity={};
        const auto wall=spawn(f,body(p::Motion3D::static_body),box({.05f,2,2}),{});
        const auto mover=spawn(f,body(p::Motion3D::dynamic_body),shape,{-1,0,0});opt_in(f,mover);move(f,mover,{-1,0,0},{120,0,0});
        auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"native box/capsule swept proxy");
        steps(w,1);check(pose(f,mover).translation.x<-.1f&&pose(f,mover).translation.x>-.4f&&p::physics_stats(w).ccd_bodies==1&&
            e::ecs_alive(f.ecs,wall),"actual authored inscribed swept sphere clamps primitive translation");
        p::physics_destroy(w);e::ecs_destroy(f.ecs);
    }
}
bool reject_configure(void *,uint32_t,const p::Ccd3D *){return false;}
void native_failure_is_atomic(){
    auto f=fixture();auto cfg=config(1);cfg.gravity={};const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.2f),{});
    opt_in(f,mover);const p::Load3D load{{},{},{.5f,0,0},{}};
    check(e::ecs_add(f.ecs,mover,f.ids.load,&load)==e::ECS_OK,"pending native CCD load");
    auto backend=p::bullet_backend();backend.configure_ccd=reject_configure;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"native backend with deliberately failing CCD callback");
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&!p::physics_stats(w).ccd_bodies&&
        pose(f,mover).translation.x==0&&velocity(f,mover).linear.x==0&&static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,mover,f.ids.load))->impulse.x==.5f,
        "native configuration failure faults without outputs or load consumption");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void unsupported_convex_source_proxy(){
    auto f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 0 0\nv 2 0 0\nv 0 2 0\nv 0 0 2\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    const auto h=request_mesh(as,"ccd-hull.obj",mesh,sizeof(mesh)-1);
    const auto mover=spawn_mesh(f,source("ccd-hull.obj",h),{p::Shape3D::convex_mesh,{},.01f},{},p::Motion3D::dynamic_body);
    opt_in(f,mover);auto cfg=mesh_config(as,1,1);cfg.gravity={};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"valid hull with unsupported CCD authoring");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!p::physics_stats(w).bodies,"no invented inscribed sphere for arbitrary authored hull");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);check(a::asset_release(as.server,h)==a::ASSET_OK,"release source");a::asset_server_destroy(as.server);
}
void native_triangle_and_edge_adjustment(){
    auto f=fixture();const auto as=assets();
    constexpr char mesh[]="v 0 -2 -2\nv 0 2 -2\nv 0 2 2\nv 0 -2 2\nf 1 2 3\nf 1 3 4\n";
    const auto h=request_mesh(as,"ccd-wall.obj",mesh,sizeof(mesh)-1);
    const auto wall=spawn_mesh(f,source("ccd-wall.obj",h),{p::Shape3D::triangle_mesh,{},0},{});
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.15f),{-1,0,0});opt_in(f,mover);move(f,mover,{-1,0,0},{120,0,0});
    auto cfg=mesh_config(as,2,1,2);cfg.gravity={};cfg.max_contact_pairs=2;cfg.mesh_colliders.triangle_edge_distance=.05f;cfg.mesh_colliders.triangle_weld_distance=.0001f;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"native BVH with CCD and edge smoothing");steps(w,1);
    const float stopped=pose(f,mover).translation.x;check(stopped<-.08f&&stopped>-.4f,"actual CCD on thin triangle surface");
    uint32_t count=0;check(p::physics_visit_contacts(w,contact,&count).status==p::PhysicsStatus::ok&&!count,"predictive triangle point not fake touching triangle");
    check(e::ecs_despawn(f.ecs,wall)==e::ECS_OK,"retire actual triangle after predictive contact");
    move(f,mover,{-1,0,0},{120,0,0});steps(w,1);check(pose(f,mover).translation.x>.8f,"removed triangle no stale predictive manifold");
    printf("BVH triangle CCD x=%.5f; edge-adjusted world valid after removal\n",double(stopped));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);check(a::asset_release(as.server,h)==a::ASSET_OK,"release CCD wall source");a::asset_server_destroy(as.server);
}
}
int main(){native_tunnelling_and_lifecycle();sensor_mask_and_validation();primitive_ccd_proxies();native_failure_is_atomic();unsupported_convex_source_proxy();native_triangle_and_edge_adjustment();puts("Native CCD actual motion clamping, opt-in and lifetime PASS");}
