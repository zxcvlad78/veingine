#include "veingine/physics/physics.hpp"
#include "veingine/physics/bullet.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/schema/registry.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Physics: %s\n",label);exit(1);}
}
struct Fixture {
    e::EcsWorld *ecs{};
    s::SceneComponents scene{};
    p::PhysicsComponents ids{};
};
static Fixture fixture(){
    Fixture f{};f.ecs=e::ecs_create({128,32,32});
    check(f.ecs&&s::scene_register(f.ecs,&f.scene)==e::ECS_OK&&p::physics_register(f.ecs,f.scene,&f.ids)==e::ECS_OK,"module registration");
    return f;
}
static p::PhysicsConfig config(uint32_t capacity){
    // Authored test environment, all dimensional bounds explicit.
    return {capacity,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4}};
}
static p::RigidBody3D body(p::Motion3D motion,uint32_t group=1,uint32_t mask=1){
    return {motion,motion==p::Motion3D::dynamic_body?2.f:0.f,.7f,0,0,0,group,mask};
}
static p::Collider3D box(s::Vec3 extents){return {p::Shape3D::box,extents,.01f};}
static p::Collider3D sphere(float radius){return {p::Shape3D::sphere,{radius,0,0},0};}
static e::EcsEntity spawn(Fixture &f,const p::RigidBody3D &b,const p::Collider3D &c,s::Vec3 at){
    e::EcsEntity entity{};const e::EcsComponent ids[]{f.ids.body};
    check(e::ecs_spawn(f.ecs,{ids,1},&entity)==e::ECS_OK,"body spawn with required components");
    const auto *initial=static_cast<const s::Transform *>(e::ecs_get_const(f.ecs,entity,f.scene.local));
    check(initial&&initial->scale.x==1&&initial->rotation.w==1&&e::ecs_has(f.ecs,entity,f.ids.collider)&&
        e::ecs_has(f.ecs,entity,f.ids.velocity)&&e::ecs_has(f.ecs,entity,f.scene.parent)&&e::ecs_has(f.ecs,entity,f.scene.global),"actual required transform, collider and velocity");
    s::Transform transform{};transform.translation=at;
    check(e::ecs_set(f.ecs,entity,f.ids.body,&b)==e::ECS_OK&&e::ecs_set(f.ecs,entity,f.ids.collider,&c)==e::ECS_OK&&
          e::ecs_set(f.ecs,entity,f.scene.local,&transform)==e::ECS_OK,"explicit authored body");
    return entity;
}
static s::Transform pose(const Fixture &f,e::EcsEntity ent){
    const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(f.ecs,ent,f.scene.local));check(t,"actual ECS transform");return *t;
}
static p::Velocity3D velocity(const Fixture &f,e::EcsEntity ent){
    const auto *v=static_cast<const p::Velocity3D *>(e::ecs_get_const(f.ecs,ent,f.ids.velocity));check(v,"actual ECS velocity");return *v;
}
static void steps(p::PhysicsWorld *w,uint32_t n){
    for(uint32_t i=0;i<n;++i){const auto r=p::physics_step(w);if(r.status!=p::PhysicsStatus::ok){fprintf(stderr,"Step %u %s entity=%u/%u\n",i,p::physics_status_text(r.status),r.entity.index,r.entity.generation);exit(1);}}
}
static p::PhysicsHit3D ray(p::PhysicsWorld *w,s::Vec3 a,s::Vec3 b,uint32_t group=1,uint32_t mask=1){
    p::PhysicsHit3D hit{};
    check(p::physics_raycast(w,{a,b,group,mask},&hit).status==p::PhysicsStatus::ok,"real ray query");
    return hit;
}
struct Touch {e::EcsEntity floor,ball;p::PhysicsWorld *world;uint32_t count{};float impulse{};bool reentry_checked{};};
static bool contact(void *opaque,const p::PhysicsContact3D &c){
    auto &t=*static_cast<Touch *>(opaque);
    if((c.a==t.floor&&c.b==t.ball)||(c.a==t.ball&&c.b==t.floor)){
        check(c.separation<=0&&fabsf(c.normal_on_b.y)>.9f,"actual contact normal/separation");
        check(c.normal_impulse>=0,"actual finite solver impulse");
        ++t.count;t.impulse+=c.normal_impulse;
        if(!t.reentry_checked){
            check(p::physics_step(t.world).status==p::PhysicsStatus::busy&&p::physics_destroy(t.world)==p::PhysicsStatus::busy,
                "visitor cannot reenter step or destroy backend");
            t.reentry_checked=true;
        }
    }
    return true;
}
static void reflection(Fixture &f){
    namespace schema=veingine::schema;
    check(schema::schema_valid(p::rigid_body_schema())&&schema::schema_valid(p::collider_schema())&&
        schema::schema_valid(p::velocity_schema()),"native schemas validated");
    check(!schema::schema_default_valid(p::rigid_body_schema())&&!schema::schema_default_valid(p::collider_schema())&&
        schema::schema_default_valid(p::velocity_schema()),"no invisible body or collider defaults");
    const schema::ComponentBinding bindings[]{{&s::transform_schema(),f.scene.local},{&p::rigid_body_schema(),f.ids.body},
        {&p::collider_schema(),f.ids.collider},{&p::velocity_schema(),f.ids.velocity}};
    auto *registry=schema::registry_bind(f.ecs,bindings,4,1024);check(registry&&schema::registry_count(registry)==4,"actual shared registry/physics bindings");
    const auto *entry=schema::registry_find(registry,"physics.body3d");
    check(entry&&entry->binding.component==f.ids.body&&entry->wire_size<=64,"single canonical schema");
    auto b=body(p::Motion3D::dynamic_body,0x80000000u,0x80000001u);b.linear_damping=.2f;b.angular_damping=.5f;
    unsigned char wire[64]{};p::RigidBody3D roundtrip{};
    check(schema::registry_wire_encode(*entry,&b,wire,entry->wire_size)&&schema::registry_wire_decode(*entry,wire,entry->wire_size,&roundtrip)&&
        roundtrip.group==b.group&&roundtrip.mask==b.mask&&roundtrip.motion==b.motion&&roundtrip.mass==b.mass&&roundtrip.linear_damping==b.linear_damping&&
        schema::schema_value_valid(p::rigid_body_schema(),&roundtrip),"actual canonical reflected body state roundtrip");
    roundtrip.mass=0;check(!schema::schema_value_valid(p::rigid_body_schema(),&roundtrip),"invalid native domain through common schema");
    schema::registry_destroy(registry);
}
static void collision(){
    auto f=fixture();const auto backend=p::bullet_backend();reflection(f);
    check(p::physics_backend_valid(backend)&&backend.capabilities==p::physics_capabilities_v1,"versioned real backend");
    auto wrong_caps=backend;wrong_caps.capabilities=0;
    check(!p::physics_backend_valid(wrong_caps),"mismatched capability table refused");
    auto bad=backend;bad.version++;
    check(!p::physics_create(f.ecs,f.scene,f.ids,config(8),bad),"unknown backend version refused");
    auto bad_config=config(8);bad_config.limits.max_extent=1e30f;
    check(!p::physics_create(f.ecs,f.scene,f.ids,bad_config,backend),"overflowing authored limits refused");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(8),backend);check(w,"physics world");
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({10,.5f,10}),{0,-.5f,0});
    const auto falling=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,4,0});
    const auto ghost=spawn(f,body(p::Motion3D::dynamic_body,2,2),sphere(.5f),{3,4,0});
    const auto kin=spawn(f,body(p::Motion3D::kinematic_body),box({.5f,.5f,.5f}),{-3,1,0});
    steps(w,30);
    const auto mid=pose(f,falling);check(mid.translation.y<3&&mid.translation.y>1&&velocity(f,falling).linear.y<0,"real gravity and ECS velocity");
    steps(w,150);
    const auto landed=pose(f,falling);const auto speed=velocity(f,falling);
    check(fabsf(landed.translation.y-.5f)<.05f&&fabsf(speed.linear.y)<.1f,"actual Bullet sphere-floor contact settled");
    Touch touch{floor,falling,w};
    check(p::physics_visit_contacts(w,contact,&touch).status==p::PhysicsStatus::ok&&touch.count&&touch.impulse>0&&touch.reentry_checked,
        "real contact manifold identifies actual ECS pair and applied impulse");

    check(pose(f,ghost).translation.y<0,"collision layers prevent contact");
    auto hit=ray(w,{0,5,0},{0,-1,0});
    check(hit.hit&&hit.entity==falling&&fabsf(hit.position.y-1)<.05f&&hit.normal.y>.9f,"actual collider ray identifies entity");
    const auto map_stats=p::physics_stats(w);
    check(map_stats.bodies==4&&map_stats.capacity==8&&!map_stats.faulted&&map_stats.core_allocated_bytes,"bounded core stats");
    auto *hierarchy=s::hierarchy_create(128);check(hierarchy&&s::hierarchy_update(hierarchy,f.ecs,f.scene)==s::HIERARCHY_OK,"physics transform integrates actual scene");
    const auto *global=static_cast<const s::GlobalTransform *>(e::ecs_get_const(f.ecs,falling,f.scene.global));
    check(global&&fabsf(global->matrix.values[13]-landed.translation.y)<1e-5f,"scene uses committed native physics transform");
    s::hierarchy_destroy(hierarchy);
    // External kinematic pose arrives through the same ECS component.
    auto k=pose(f,kin);k.translation={-4,2,0};
    check(e::ecs_set(f.ecs,kin,f.scene.local,&k)==e::ECS_OK,"edit kinematic transform");
    steps(w,1);
    check(ray(w,{-4,5,0},{-4,-1,0}).entity==kin&&ray(w,{-3,5,0},{-3,-1,0}).entity==floor,"actual kinematic relocation updates broadphase");
    // Authored geometry replacement is admitted and old shape removed.
    const auto larger=sphere(.8f);
    check(e::ecs_set(f.ecs,falling,f.ids.collider,&larger)==e::ECS_OK,"explicit collider edit");
    steps(w,100);
    check(fabsf(pose(f,falling).translation.y-.8f)<.05f,"actual collider replacement settles at updated radius");
    p::Velocity3D launch{};launch.linear.y=4;
    check(e::ecs_set(f.ecs,falling,f.ids.velocity,&launch)==e::ECS_OK,"ECS edit actual velocity");
    steps(w,10);
    check(pose(f,falling).translation.y>1.1f&&velocity(f,falling).linear.y>0,"dynamic velocity input wakes body");
    // Invalid authored body does not advance any simulation.
    const auto before=pose(f,falling);
    auto invalid=pose(f,kin);invalid.scale.x=2;
    check(e::ecs_set(f.ecs,kin,f.scene.local,&invalid)==e::ECS_OK,"invalid scale authored");
    const auto rejected=p::physics_step(w);
    check(rejected.status==p::PhysicsStatus::invalid_transform&&rejected.entity==kin&&pose(f,falling).translation.y==before.translation.y&&
        p::physics_stats(w).bodies==4&&!p::physics_stats(w).faulted,"atomic input validation before backend stepping");
    check(e::ecs_set(f.ecs,kin,f.scene.local,&k)==e::ECS_OK,"repair invalid author data");
    steps(w,1);
    // No stale backend pointer exposed after despawn before fixed synchronization.
    check(e::ecs_despawn(f.ecs,kin)==e::ECS_OK,"actual ECS despawn");
    hit={};const p::Ray3D query{{-4,5,0},{-4,-1,0},1,1};
    check(p::physics_raycast(w,query,&hit).status==p::PhysicsStatus::stale&&!hit.hit,"stale hit refused before sync");
    const auto reused=spawn(f,body(p::Motion3D::kinematic_body),box({.5f,.5f,.5f}),{-4,4,0});
    check(reused.index==kin.index&&reused.generation!=kin.generation,"actual generation reuse");
    steps(w,1);
    check(ray(w,{-4,8,0},{-4,-1,0}).entity==reused&&p::physics_stats(w).bodies==4,"stale slot removed, new generation exact");
    // Same published body data and capacity; no hot path core memory growth.
    steps(w,1);check(p::physics_stats(w).core_allocated_bytes==map_stats.core_allocated_bytes,"fixed allocated core workspace");
    printf("Bullet 3D: landed y=%.5f velocity=%.5f, typed ECS generations, collision masks, kinematic/replacement/ray and atomic invalid input; core bytes=%zu\n",
        double(landed.translation.y),double(speed.linear.y),map_stats.core_allocated_bytes);
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static void capacity(){
    auto f=fixture();auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(2),p::bullet_backend());check(w,"capacity world");
    const auto a=spawn(f,body(p::Motion3D::static_body),box({1,.5f,1}),{0,0,0});
    auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,3,0});
    steps(w,1);const auto before=pose(f,b);const auto c=spawn(f,body(p::Motion3D::static_body),box({1,.5f,1}),{4,0,0});
    check(p::physics_step(w).status==p::PhysicsStatus::capacity&&p::physics_stats(w).bodies==2&&pose(f,b).translation.y==before.translation.y,
        "capacity failure does not mutate prior active world");
    check(e::ecs_despawn(f.ecs,a)==e::ECS_OK,"release capacity");
    steps(w,1);check(p::physics_stats(w).bodies==2&&ray(w,{4,5,0},{4,-2,0}).entity==c,"capacity reclaimed without ECS clone");
    check(e::ecs_remove(f.ecs,b,f.ids.body)==e::ECS_OK,"remove rigid body component while scene entity remains");
    steps(w,1);check(e::ecs_alive(f.ecs,b)&&p::physics_stats(w).bodies==1&&!ray(w,{0,5,0},{0,-2,0}).hit,"component removal releases real body");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static void malformed_binding(){
    auto *w=e::ecs_create({32,32,32});s::SceneComponents scene{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK,"raw fixture scene");
    p::PhysicsComponents ids{};
    check(e::ecs_register(w,p::rigid_body_schema().storage,&ids.body)==e::ECS_OK&&
          e::ecs_register(w,p::collider_schema().storage,&ids.collider)==e::ECS_OK&&
          e::ecs_register(w,p::velocity_schema().storage,&ids.velocity)==e::ECS_OK,"raw ids without requirements");
    e::EcsEntity ent{};check(e::ecs_spawn(w,{&ids.body,1},&ent)==e::ECS_OK,"raw body lacks required columns");
    auto *physics=p::physics_create(w,scene,ids,config(2),p::bullet_backend());check(physics,"mapping shape valid");
    const auto r=p::physics_step(physics);
    check(r.status==p::PhysicsStatus::invalid&&r.entity==ent&&!p::physics_stats(physics).bodies,"missing composition fails closed instead of silently disappearing");
    p::physics_destroy(physics);e::ecs_destroy(w);
}
static void hash_and_capabilities(){
    auto f=fixture();auto backend=p::bullet_backend();
    backend.capabilities=0;backend.raycast=nullptr;backend.contacts=nullptr;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(4),backend);check(w,"real backend with optional queries disabled");
    p::PhysicsHit3D hit{};
    check(p::physics_raycast(w,{{0,3,0},{0,-1,0},1,1},&hit).status==p::PhysicsStatus::unsupported,"capabilities are explicit");
    // Map size is eight for capacity four; chosen fixture creates an actual
    // occupied linear-probe collision cluster and deletes its first entry.
    const auto a=spawn(f,body(p::Motion3D::static_body),box({.4f,.4f,.4f}),{0,0,0});
    for(uint32_t i=0;i<7;++i){e::EcsEntity dummy{};check(e::ecs_spawn(f.ecs,{},&dummy)==e::ECS_OK,"filler");}
    const auto b=spawn(f,body(p::Motion3D::static_body),box({.4f,.4f,.4f}),{2,0,0});
    for(uint32_t i=0;i<7;++i){e::EcsEntity dummy{};check(e::ecs_spawn(f.ecs,{},&dummy)==e::ECS_OK,"filler");}
    const auto c=spawn(f,body(p::Motion3D::static_body),box({.4f,.4f,.4f}),{4,0,0});
    check((a.index&7)==(b.index&7)&&(b.index&7)==(c.index&7),"actual hash collision");
    steps(w,1);check(e::ecs_despawn(f.ecs,a)==e::ECS_OK,"remove first in probe chain");
    steps(w,1);check(p::physics_stats(w).bodies==2,"remaining colliding slots preserved");
    const auto d=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{0,2,0});
    steps(w,1);check(d.index==a.index&&p::physics_stats(w).bodies==3&&pose(f,d).translation.y<2,"recycled colliding entry exact");
    steps(w,1);check(p::physics_stats(w).bodies==3,"no duplicate backend body");
    check(p::physics_visit_contacts(w,contact,nullptr).status==p::PhysicsStatus::unsupported,"optional contact API unsupported");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static void shapes_damping_and_filters(){
    auto f=fixture();auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(8),p::bullet_backend());check(w,"shape world");
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({10,.5f,10}),{0,-.5f,0});
    const auto cube=spawn(f,body(p::Motion3D::dynamic_body),box({.5f,.5f,.5f}),{-2,4,0});
    const auto capsule=spawn(f,body(p::Motion3D::dynamic_body),{p::Shape3D::capsule_y,{.3f,.6f,0},0},{2,4,0});
    const auto high=spawn(f,body(p::Motion3D::static_body,0x80000000u,0x80000000u),box({.3f,.3f,.3f}),{4,2,0});
    steps(w,180);
    check(fabsf(pose(f,cube).translation.y-.5f)<.05f&&fabsf(pose(f,capsule).translation.y-.9f)<.05f,"actual dynamic box and Y capsule shapes");
    check(ray(w,{4,5,0},{4,-1,0},0x80000000u,0x80000000u).entity==high&&
        ray(w,{4,5,0},{4,-1,0},1,1).entity==floor,"actual high-bit 32-bit collision filtering");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);

    f=fixture();auto cfg=config(2);cfg.gravity={};w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"damping world");
    auto damped=body(p::Motion3D::dynamic_body);damped.linear_damping=.5f;damped.angular_damping=.5f;
    const auto a=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{0,0,0});
    const auto b=spawn(f,damped,sphere(.3f),{0,4,0});
    const p::Velocity3D v{{2,0,0},{0,1,0}};
    check(e::ecs_set(f.ecs,a,f.ids.velocity,&v)==e::ECS_OK&&e::ecs_set(f.ecs,b,f.ids.velocity,&v)==e::ECS_OK,"authored momentum");
    steps(w,60);
    check(velocity(f,a).linear.x>1.99f&&velocity(f,b).linear.x<1.1f&&velocity(f,b).angular.y<.55f&&pose(f,b).translation.x<pose(f,a).translation.x,
        "real authored damping affects Bullet output, no hidden coefficient");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);

    f=fixture();cfg=config(1);cfg.gravity={};w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"rotation world");
    const auto long_box=spawn(f,body(p::Motion3D::dynamic_body),box({1,.25f,.25f}),{0,2,0});
    steps(w,1);check(fabsf(ray(w,{0,5,0},{0,0,0}).position.y-2.25f)<.03f,"actual unrotated thin box");
    auto rotated=pose(f,long_box);rotated.rotation={0,0,.707106781f,.707106781f};
    check(e::ecs_set(f.ecs,long_box,f.scene.local,&rotated)==e::ECS_OK,"ECS orientation write");
    steps(w,1);check(fabsf(ray(w,{0,5,0},{0,0,0}).position.y-3.f)<.03f,"actual rotated dynamic geometry and new inertia");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static bool refuse_read(void *,uint32_t,p::BodyState3D *){return false;}
static bool invalid_second_read(void *ctx,uint32_t slot,p::BodyState3D *out){
    if(!p::bullet_backend().read(ctx,slot,out))return false;
    if(slot==1)out->pose.translation.x=NAN;
    return true;
}
static void atomic_outputs(){
    auto f=fixture();const auto a=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{0,4,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{3,4,0});
    auto backend=p::bullet_backend();backend.read=invalid_second_read;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(2),backend);check(w,"invalid output fixture");
    const auto r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&
        pose(f,a).translation.y==4.f&&pose(f,b).translation.y==4.f&&velocity(f,a).linear.y==0&&velocity(f,b).linear.y==0,
        "nonfinite second native result cannot partially publish the first body");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}

static void backend_failure(){
    auto f=fixture();const auto e=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,4,0});
    auto backend=p::bullet_backend();backend.read=refuse_read; // inject a read failure after real Bullet step
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(2),backend);check(w,"injected failure world");
    const auto original=pose(f,e);
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&
        pose(f,e).translation.y==original.translation.y&&p::physics_step(w).status==p::PhysicsStatus::faulted,
        "failed backend output is not published; fail closed");
    p::physics_destroy(w);
    w=p::physics_create(f.ecs,f.scene,f.ids,config(2),p::bullet_backend());check(w,"rebuild from unchanged ECS");
    steps(w,1);check(pose(f,e).translation.y<original.translation.y,"actual backend restarts from ECS");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
int main(){collision();capacity();malformed_binding();hash_and_capabilities();shapes_damping_and_filters();atomic_outputs();backend_failure();puts("Physics real Bullet backend PASS");}
