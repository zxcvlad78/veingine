#include "test_fixture.hpp"

namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
struct Events {p::PhysicsWorld *world{};p::PhysicsContactEvent3D values[8]{};uint32_t count{};bool stop{};};
bool events(void *opaque,const p::PhysicsContactEvent3D &event){
    auto &ctx=*static_cast<Events *>(opaque);
    check(ctx.count<8,"bounded test event readout");
    ctx.values[ctx.count++]=event;
    check(p::physics_step(ctx.world).status==p::PhysicsStatus::busy&&p::physics_destroy(ctx.world)==p::PhysicsStatus::busy&&
        p::physics_visit_contact_events(ctx.world,events,&ctx).status==p::PhysicsStatus::busy,"event visitor cannot reenter owner");
    return !ctx.stop;
}
Events read(p::PhysicsWorld *w,bool stop=false){Events out{w};out.stop=stop;
    check(p::physics_visit_contact_events(w,events,&out).status==p::PhysicsStatus::ok,"actual committed pair events");return out;}
bool same(const p::PhysicsContactEvent3D &ev,e::EcsEntity a,e::EcsEntity b,p::ContactPhase phase){
    return ev.a==a&&ev.b==b&&ev.phase==phase;
}
void expect_one(p::PhysicsWorld *w,e::EcsEntity a,e::EcsEntity b,p::ContactPhase phase){
    const auto list=read(w);check(list.count==1&&same(list.values[0],a,b,phase),"one canonical pair lifecycle event");
}
void place(Fixture &f,e::EcsEntity entity,s::Vec3 at){
    auto transform=pose(f,entity);transform.translation=at;
    const p::Velocity3D v{};
    check(e::ecs_set(f.ecs,entity,f.scene.local,&transform)==e::ECS_OK&&e::ecs_set(f.ecs,entity,f.ids.velocity,&v)==e::ECS_OK,"author actual reposition and clear velocity");
}
bool count_point(void *opaque,const p::PhysicsContact3D &){++*static_cast<uint32_t *>(opaque);return true;}
// Feed both directions of every actual Bullet point through the real bridge.
// This does not invent a contact or require a special Bullet data order.
struct Reverse {p::BackendContactVisitor visitor;void *user;};
bool both_directions(void *opaque,const p::BackendContact3D &point){
    auto &r=*static_cast<Reverse *>(opaque);if(!r.visitor(r.user,point))return false;
    auto reverse=point;reverse.a=point.b;reverse.b=point.a;reverse.point_a=point.point_b;reverse.point_b=point.point_a;
    reverse.normal_on_b={-point.normal_on_b.x,-point.normal_on_b.y,-point.normal_on_b.z};return r.visitor(r.user,reverse);
}
bool duplicate_reverse(void *ctx,float distance,p::BackendContactVisitor visitor,void *user){
    Reverse r{visitor,user};return p::bullet_backend().contacts(ctx,distance,both_directions,&r);
}
void lifecycle(){
    auto f=fixture();auto cfg=config(2);auto backend=p::bullet_backend();
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({5,.5f,5}),{0,-.5f,0});
    const auto cube=spawn(f,body(p::Motion3D::dynamic_body),box({.5f,.5f,.5f}),{0,.48f,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"raw contact mode stays available");
    check(p::physics_visit_contact_events(w,events,nullptr).status==p::PhysicsStatus::unsupported,"disabled lifecycle has no hidden state");
    const auto disabled_bytes=p::physics_stats(w).core_allocated_bytes;p::physics_destroy(w);
    cfg.max_contact_pairs=1;
    auto no_contacts=backend;no_contacts.capabilities&=~p::physics_contacts;no_contacts.contacts=nullptr;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,no_contacts),"cannot enable lifecycle without real contacts capability");
    auto old_backend=backend;old_backend.version=3;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,old_backend),"old config ABI not silently accepted");
    backend.contacts=duplicate_reverse;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"tracked actual contacts, distinct-pair cap one");
    check(read(w).count==0&&p::physics_stats(w).contact_step==0,"no events fabricated before step");
    const auto allocated=p::physics_stats(w).core_allocated_bytes;check(allocated>disabled_bytes,"optional history accounted");
    steps(w,1);expect_one(w,floor,cube,p::ContactPhase::begin);
    uint32_t points=0;check(p::physics_visit_contacts(w,count_point,&points).status==p::PhysicsStatus::ok&&points>=4,"multi-point and reversed actual manifold collapsed to one pair");
    expect_one(w,floor,cube,p::ContactPhase::begin); // read does not consume
    steps(w,1);expect_one(w,floor,cube,p::ContactPhase::persist);
    const auto snapshot=p::physics_stats(w);check(snapshot.contact_pairs==1&&snapshot.contact_step==2&&snapshot.contact_capacity==1,"published pair stats");
    auto invalid=pose(f,cube);invalid.scale.x=2;
    check(e::ecs_set(f.ecs,cube,f.scene.local,&invalid)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_transform,"preflight refuses before solver");
    check(p::physics_stats(w).contact_step==2,"preflight preserves epoch");expect_one(w,floor,cube,p::ContactPhase::persist);
    invalid.scale.x=1;check(e::ecs_set(f.ecs,cube,f.scene.local,&invalid)==e::ECS_OK,"fix transform");
    // Remove old generation and create new contacting entity at same index.
    check(e::ecs_despawn(f.ecs,cube)==e::ECS_OK,"despawn contacting generation");
    const auto replacement=spawn(f,body(p::Motion3D::dynamic_body),box({.5f,.5f,.5f}),{0,.48f,0});
    check(replacement.index==cube.index&&replacement.generation!=cube.generation,"actual ECS generation reuse");
    steps(w,1);const auto replaced=read(w);
    check(replaced.count==2&&same(replaced.values[0],floor,cube,p::ContactPhase::end)&&
        same(replaced.values[1],floor,replacement,p::ContactPhase::begin)&&!e::ecs_alive(f.ecs,cube),"historical end and current begin coexist at pair cap one");
    check(read(w,true).count==1&&read(w).count==2,"early stop is non-consuming");
    steps(w,1);expect_one(w,floor,replacement,p::ContactPhase::persist);
    place(f,replacement,{0,4,0});steps(w,1);expect_one(w,floor,replacement,p::ContactPhase::end);
    steps(w,1);check(read(w).count==0&&p::physics_stats(w).contact_pairs==0,"no repeated end");
    place(f,replacement,{0,.48f,0});steps(w,1);expect_one(w,floor,replacement,p::ContactPhase::begin);
    check(e::ecs_remove(f.ecs,replacement,f.ids.body)==e::ECS_OK,"remove body while ECS entity remains");
    steps(w,1);expect_one(w,floor,replacement,p::ContactPhase::end);
    check(e::ecs_alive(f.ecs,replacement)&&p::physics_stats(w).core_allocated_bytes==allocated,"stable bounded allocation and historical component removal");
    printf("Lifecycle: %u genuine manifold rows -> one canonical pair; core optional bytes=%zu; generation reuse, preflight, early stop, contact separation/removal passed\n",points,allocated-disabled_bytes);
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
// Observes actual positive-separation points without altering their geometry.
struct PositiveProbe {p::BackendContactVisitor visitor;void *user;};
uint32_t positive_points{};
bool observe_positive(void *opaque,const p::BackendContact3D &point){
    auto &probe=*static_cast<PositiveProbe *>(opaque);if(point.separation>0)++positive_points;return probe.visitor(probe.user,point);
}
bool positive_probe(void *ctx,float distance,p::BackendContactVisitor visitor,void *user){
    PositiveProbe probe{visitor,user};return p::bullet_backend().contacts(ctx,distance,observe_positive,&probe);
}
void release_hysteresis(){
    auto f=fixture();auto cfg=config(2);cfg.gravity={};cfg.max_contact_pairs=1;cfg.contact_release_distance=.001f;
    auto backend=p::bullet_backend();backend.contacts=positive_probe;
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({5,.5f,5}),{0,-.5f,0});
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,.5005f,0});
    auto bad=cfg;bad.contact_release_distance=NAN;check(!p::physics_create(f.ecs,f.scene,f.ids,bad,backend),"nonfinite release distance rejected");
    bad=cfg;bad.max_contact_pairs=0;check(!p::physics_create(f.ecs,f.scene,f.ids,bad,backend),"hysteresis requires enabled history");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"release hysteresis world");
    positive_points=0;steps(w,1);const auto initial_positive=positive_points;
    check(initial_positive>0&&read(w).count==0&&p::physics_stats(w).contact_pairs==0,"positive separation must not create new begin");
    place(f,ball,{0,.499f,0});steps(w,1);expect_one(w,floor,ball,p::ContactPhase::begin);
    place(f,ball,{0,.5005f,0});positive_points=0;steps(w,1);
    check(positive_points>0,"actual positive speculative point inside authored release distance");
    expect_one(w,floor,ball,p::ContactPhase::persist);
    uint32_t raw=0;check(p::physics_visit_contacts(w,count_point,&raw).status==p::PhysicsStatus::ok&&raw==0,"raw manifold query stays strict touching only");
    place(f,ball,{0,.505f,0});steps(w,1);expect_one(w,floor,ball,p::ContactPhase::end);
    place(f,ball,{0,.5005f,0});positive_points=0;steps(w,1);
    check(positive_points>0&&read(w).count==0,"actual speculative point cannot restart ended pair");
    printf("Release hysteresis: initial positive points=%u; true separation ends, and no speculative begin\n",initial_positive);
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void capacity(){
    auto f=fixture();auto cfg=config(3);cfg.max_contact_pairs=1;
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({5,.5f,5}),{0,-.5f,0});
    const auto left=spawn(f,body(p::Motion3D::dynamic_body),box({.5f,.5f,.5f}),{-2,.48f,0});
    const auto right=spawn(f,body(p::Motion3D::dynamic_body),box({.5f,.5f,.5f}),{2,.48f,0});
    const p::Load3D load{{1,0,0},{},{},{}};check(e::ecs_add(f.ecs,left,f.ids.load,&load)==e::ECS_OK,"real queued load before overflow");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"bounded failure fixture");
    const auto result=p::physics_step(w);const auto stats=p::physics_stats(w);
    const auto *pending=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,left,f.ids.load));
    check(result.status==p::PhysicsStatus::contact_capacity&&stats.faulted&&stats.contact_step==0&&stats.contact_pairs==0&&
        pose(f,left).translation.y==.48f&&pose(f,right).translation.y==.48f&&velocity(f,left).linear.x==0&&pending&&pending->force.x==1&&
        p::physics_visit_contact_events(w,events,nullptr).status==p::PhysicsStatus::faulted,"real distinct pair overflow fails closed before publish and load consumption");
    p::physics_destroy(w);cfg.max_contact_pairs=2;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"retry with explicit larger budget");steps(w,1);
    const auto list=read(w);check(list.count==2&&same(list.values[0],floor,left,p::ContactPhase::begin)&&same(list.values[1],floor,right,p::ContactPhase::begin),"both actual pairs canonically ordered after retry");
    pending=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,left,f.ids.load));check(pending&&pending->force.x==0,"retry consumes original load exactly once");
    steps(w,1);const auto persist=read(w);check(persist.count==2&&same(persist.values[0],floor,left,p::ContactPhase::persist)&&same(persist.values[1],floor,right,p::ContactPhase::persist),"exact two persistent pairs");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
bool fail_after_actual(void *ctx,float distance,p::BackendContactVisitor visit,void *user){p::bullet_backend().contacts(ctx,distance,visit,user);return false;}
struct Bad {p::BackendContactVisitor visitor;void *user;bool seen{};};
bool invalid_second(void *opaque,const p::BackendContact3D &c){auto &b=*static_cast<Bad *>(opaque);auto row=c;if(b.seen)row.normal_impulse=NAN;b.seen=true;return b.visitor(b.user,row);}
bool invalid_after_actual(void *ctx,float distance,p::BackendContactVisitor visit,void *user){Bad b{visit,user};return p::bullet_backend().contacts(ctx,distance,invalid_second,&b);}
void backend_fault(){
    auto f=fixture();auto cfg=config(2);cfg.max_contact_pairs=2;
    spawn(f,body(p::Motion3D::static_body),box({5,.5f,5}),{0,-.5f,0});
    const auto cube=spawn(f,body(p::Motion3D::dynamic_body),box({.5f,.5f,.5f}),{0,.48f,0});
    const auto original=pose(f,cube);auto backend=p::bullet_backend();
    const decltype(backend.contacts) invalid_callbacks[]{fail_after_actual,invalid_after_actual};
    for(auto invalid:invalid_callbacks){
        backend.contacts=invalid;auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"actual contact callback failure fixture");
        check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&p::physics_stats(w).contact_step==0&&
            pose(f,cube).translation.y==original.translation.y&&p::physics_visit_contact_events(w,events,nullptr).status==p::PhysicsStatus::faulted,"malformed or failed actual contact output cannot publish ECS or event prefix");
        p::physics_destroy(w);
    }
    e::ecs_destroy(f.ecs);
}
}
int main(){lifecycle();release_hysteresis();capacity();backend_fault();puts("Physics actual contact lifecycle PASS");}
