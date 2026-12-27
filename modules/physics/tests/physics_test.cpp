#include "test_fixture.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
static void registration_capacity(){
    constexpr uint32_t required=s::scene_component_count+p::physics_component_count;
    auto *exact=e::ecs_create({2,required,4});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(exact&&s::scene_register(exact,&scene)==e::ECS_OK&&p::physics_register(exact,scene,&ids)==e::ECS_OK&&
          e::ecs_stats(exact).components==required&&p::physics_components_valid(exact,scene,ids),
          "exact scene and physics registration capacity");
    e::ecs_destroy(exact);
    auto *short_world=e::ecs_create({2,required-1,4});scene={};
    check(short_world&&s::scene_register(short_world,&scene)==e::ECS_OK,"one-short scene registration");
    p::PhysicsComponents rejected;memset(&rejected,0xA5,sizeof(rejected));const auto before=rejected;
    check(p::physics_register(short_world,scene,&rejected)==e::ECS_LIMIT&&
          !memcmp(&rejected,&before,sizeof(rejected))&&e::ecs_stats(short_world).components==s::scene_component_count,
          "one-short physics registration refuses atomically without output change");
    e::ecs_destroy(short_world);
}
static uint32_t cached_body_adds{},cached_body_removes{};
static bool cached_body_add(void *context,uint32_t slot,const p::RigidBody3D &b,const p::Collider3D &c,const p::BodyState3D &state,bool sensor){
    ++cached_body_adds;return p::bullet_backend().add(context,slot,b,c,state,sensor);
}
static void cached_body_remove(void *context,uint32_t slot){++cached_body_removes;p::bullet_backend().remove(context,slot);}
static void validated_descriptor_reuse(){
    auto f=fixture();const auto initial=body(p::Motion3D::dynamic_body);
    const auto shape=sphere(.5f);const auto actor=spawn(f,initial,shape,{0,4,0});
    auto backend=p::bullet_backend();backend.add=cached_body_add;backend.remove=cached_body_remove;
    cached_body_adds=0;cached_body_removes=0;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(2),backend);check(w,"validated descriptor reuse fixture");
    steps(w,2);check(cached_body_adds==1&&!cached_body_removes,"unchanged descriptor retains native body");
    const auto prior=pose(f,actor);
    auto *b=static_cast<p::RigidBody3D *>(e::ecs_get(f.ecs,actor,f.ids.body));
    auto *c=static_cast<p::Collider3D *>(e::ecs_get(f.ecs,actor,f.ids.collider));
    auto *v=static_cast<p::Velocity3D *>(e::ecs_get(f.ecs,actor,f.ids.velocity));
    check(b&&c&&v,"mutable actual ECS descriptor and state");
    const auto prior_velocity=*v;
    auto reject=[&](){
        const auto result=p::physics_step(w);
        check(result.status==p::PhysicsStatus::invalid_body&&result.entity==actor&&cached_body_adds==1&&!cached_body_removes&&
              pose(f,actor).translation.y==prior.translation.y&&!p::physics_stats(w).faulted,
              "changed invalid authoring refused before native mutation");
    };
    // Deliberately use raw mutable ECS columns: no reliance on setter/schema validation.
    b->motion=p::Motion3D::invalid;reject();*b=initial;
    b->mass=NAN;reject();*b=initial;
    b->friction=config(2).limits.max_friction+1;reject();*b=initial;
    b->restitution=2;reject();*b=initial;
    b->linear_damping=2;reject();*b=initial;
    b->angular_damping=2;reject();*b=initial;
    b->group=0;reject();*b=initial;
    c->shape=p::Shape3D::invalid;reject();*c=shape;
    c->dimensions.x=NAN;reject();*c=shape;
    c->dimensions.x=config(2).limits.max_extent+1;reject();*c=shape;
    c->dimensions.y=1;reject();*c=shape;
    c->convex_margin=.01f;reject();*c=shape;
    v->linear.x=NAN;reject();*v=prior_velocity;
    v->angular.y=config(2).limits.max_angular_speed+1;reject();*v=prior_velocity;
    auto *transform=static_cast<s::Transform *>(e::ecs_get(f.ecs,actor,f.scene.local));
    check(transform,"actual mutable ECS transform");
    auto reject_pose=[&](){
        const auto result=p::physics_step(w);
        check(result.status==p::PhysicsStatus::invalid_transform&&result.entity==actor&&cached_body_adds==1&&!cached_body_removes&&
              velocity(f,actor).linear.y==prior_velocity.linear.y&&!p::physics_stats(w).faulted,
              "unchanged body still validates changed transform before native mutation");
    };
    transform->rotation={0,0,0,0};reject_pose();*transform=prior;
    transform->translation.x=NAN;reject_pose();*transform=prior;
    transform->scale.y=2;reject_pose();*transform=prior;
    // A changed but valid definition is admitted exactly once.
    b->mask=2;steps(w,1);check(cached_body_adds==2&&cached_body_removes==1,"valid changed mask replaces body");
    steps(w,1);check(cached_body_adds==2&&cached_body_removes==1,"new validated snapshot reused");
    check(e::ecs_despawn(f.ecs,actor)==e::ECS_OK,"despawn old descriptor generation");
    const auto next=spawn(f,initial,shape,{0,6,0});
    check(next.index==actor.index&&next.generation!=actor.generation,"recycled ECS descriptor identity");
    auto *next_body=static_cast<p::RigidBody3D *>(e::ecs_get(f.ecs,next,f.ids.body));
    check(next_body,"new generation body");next_body->mass=0;
    const auto rejected=p::physics_step(w);check(rejected.status==p::PhysicsStatus::invalid_body&&rejected.entity==next&&
        cached_body_adds==2&&cached_body_removes==1,"new generation validation precedes old native retirement");
    *next_body=initial;steps(w,1);check(cached_body_adds==3&&cached_body_removes==2,"valid new generation replaces native identity");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    puts("Physics: exact validated descriptors, invalid changed fields, unchanged dynamic-state validation and generation reuse PASS");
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
        schema::schema_valid(p::velocity_schema())&&schema::schema_valid(p::load_schema()),"native schemas validated");
    check(!schema::schema_default_valid(p::rigid_body_schema())&&!schema::schema_default_valid(p::collider_schema())&&
        schema::schema_default_valid(p::velocity_schema())&&schema::schema_default_valid(p::load_schema()),"no invisible body or collider defaults");
    const schema::ComponentBinding bindings[]{{&s::transform_schema(),f.scene.local},{&p::rigid_body_schema(),f.ids.body},
        {&p::collider_schema(),f.ids.collider},{&p::velocity_schema(),f.ids.velocity},{&p::load_schema(),f.ids.load}};
    auto *registry=schema::registry_bind(f.ecs,bindings,5,1024);check(registry&&schema::registry_count(registry)==5,"actual shared registry/physics bindings");
    const auto *entry=schema::registry_find(registry,"physics.body3d");
    check(entry&&entry->binding.component==f.ids.body&&entry->wire_size<=64,"single canonical schema");
    auto b=body(p::Motion3D::dynamic_body,0x80000000u,0x80000001u);b.linear_damping=.2f;b.angular_damping=.5f;
    unsigned char wire[64]{};p::RigidBody3D roundtrip{};
    check(schema::registry_wire_encode(*entry,&b,wire,entry->wire_size)&&schema::registry_wire_decode(*entry,wire,entry->wire_size,&roundtrip)&&
        roundtrip.group==b.group&&roundtrip.mask==b.mask&&roundtrip.motion==b.motion&&roundtrip.mass==b.mass&&roundtrip.linear_damping==b.linear_damping&&
        schema::schema_value_valid(p::rigid_body_schema(),&roundtrip),"actual canonical reflected body state roundtrip");
    roundtrip.mass=0;check(!schema::schema_value_valid(p::rigid_body_schema(),&roundtrip),"invalid native domain through common schema");
    const auto *load_entry=schema::registry_find(registry,"physics.load3d");
    const p::Load3D load{{1,2,3},{4,5,6},{7,8,9},{10,11,12}};
    p::Load3D decoded{};
    check(load_entry&&load_entry->binding.component==f.ids.load&&load_entry->wire_size==12*sizeof(float)&&
        schema::registry_wire_encode(*load_entry,&load,wire,load_entry->wire_size)&&
        schema::registry_wire_decode(*load_entry,wire,load_entry->wire_size,&decoded)&&
        decoded.force.x==1&&decoded.torque.z==6&&decoded.impulse.y==8&&decoded.angular_impulse.z==12,
        "load uses existing registry wire codec with explicit SI fields");
    decoded.torque.y=NAN;check(!schema::schema_value_valid(p::load_schema(),&decoded),"nonfinite reflected load refused");
    schema::registry_destroy(registry);
}
static void collision(){
    auto f=fixture();const auto backend=p::bullet_backend();reflection(f);
    check(p::physics_backend_valid(backend)&&backend.capabilities==p::physics_capabilities_v10,"versioned real backend");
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
          e::ecs_register(w,p::velocity_schema().storage,&ids.velocity)==e::ECS_OK&&
          e::ecs_register(w,p::load_schema().storage,&ids.load)==e::ECS_OK&&
          e::ecs_register(w,p::constraint_schema().storage,&ids.constraint)==e::ECS_OK&&
          e::ecs_register(w,{sizeof(p::ConstraintBodies3D),alignof(p::ConstraintBodies3D),e::ECS_SPARSE},&ids.constraint_bodies)==e::ECS_OK&&
          e::ecs_register(w,p::mesh_collider_source_schema().storage,&ids.mesh_source)==e::ECS_OK&&
          e::ecs_register(w,p::compound_child_schema().storage,&ids.compound_child)==e::ECS_OK&&
          e::ecs_register(w,p::rigid_body2d_schema().storage,&ids.body2d)==e::ECS_OK&&
          e::ecs_register(w,p::collider2d_schema().storage,&ids.collider2d)==e::ECS_OK&&
          e::ecs_register(w,p::velocity2d_schema().storage,&ids.velocity2d)==e::ECS_OK&&
          e::ecs_register(w,p::load2d_schema().storage,&ids.load2d)==e::ECS_OK&&
          e::ecs_register(w,p::sensor2d_schema().storage,&ids.sensor2d)==e::ECS_OK&&
          e::ecs_register(w,p::sensor_schema().storage,&ids.sensor)==e::ECS_OK&&
          e::ecs_register(w,p::ccd_schema().storage,&ids.ccd)==e::ECS_OK&&
          e::ecs_register(w,p::ccd2d_schema().storage,&ids.ccd2d)==e::ECS_OK&&
          e::ecs_register(w,p::constraint2d_schema().storage,&ids.constraint2d)==e::ECS_OK&&
          e::ecs_register(w,p::compound_child2d_schema().storage,&ids.compound_child2d)==e::ECS_OK&&
          e::ecs_register(w,p::polygon2d_schema().storage,&ids.polygon2d)==e::ECS_OK&&
          e::ecs_register(w,p::chain_collider_source2d_schema().storage,&ids.chain_source2d)==e::ECS_OK&&
          e::ecs_register(w,p::ccd_linear_cast_schema().storage,&ids.ccd_linear_cast)==e::ECS_OK,"raw ids without requirements");
    e::EcsEntity ent{};check(e::ecs_spawn(w,{&ids.body,1},&ent)==e::ECS_OK,"raw body lacks required columns");
    auto *physics=p::physics_create(w,scene,ids,config(2),p::bullet_backend());check(physics,"mapping shape valid");
    const auto r=p::physics_step(physics);
    check(r.status==p::PhysicsStatus::invalid&&r.entity==ent&&!p::physics_stats(physics).bodies,"missing composition fails closed instead of silently disappearing");
    p::physics_destroy(physics);e::ecs_destroy(w);
}
static void hash_and_capabilities(){
    auto f=fixture();auto backend=p::bullet_backend();
    backend.capabilities=0;backend.raycast=nullptr;backend.contacts=nullptr;backend.apply_load=nullptr;backend.add_constraint=nullptr;backend.remove_constraint=nullptr;backend.add_mesh=nullptr;backend.add_compound=nullptr;backend.overlaps=nullptr;backend.sweep=nullptr;backend.configure_ccd=nullptr;backend.query_overlap=nullptr;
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
static void adaptive_body_index(){
    constexpr uint32_t body_capacity=5,dense_capacity=9,sparse_capacity=128,old_hash_capacity=16;
    size_t bytes[2]{};const uint32_t capacities[]{dense_capacity,sparse_capacity};
    for(uint32_t i=0;i<2;++i){
        auto f=fixture(capacities[i]);auto cfg=config(body_capacity);cfg.gravity={};cfg.max_query_hits=body_capacity;
        const auto first=spawn(f,body(p::Motion3D::static_body),sphere(.4f),{0,0,0});
        const auto middle=spawn(f,body(p::Motion3D::static_body),sphere(.4f),{2,0,0});
        for(uint32_t n=3;n<capacities[i];++n){e::EcsEntity dummy{};check(e::ecs_spawn(f.ecs,{},&dummy)==e::ECS_OK,"fill ECS to final index");}
        const auto high=spawn(f,body(p::Motion3D::static_body),sphere(.4f),{4,0,0});
        check(high.index==capacities[i]-1,"actual final ECS index");
        auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual adaptive 3D index world");
        bytes[i]=p::physics_stats(w).core_allocated_bytes;steps(w,1);
        p::OverlapQuery3D query{sphere(.1f),{{4,0,0},{0,0,0,1}},1,1};
        p::PhysicsVolumeHit3D hit[2]{};uint32_t count=77;
        check(p::physics_query_overlap(w,query,hit,2,&count,high).status==p::PhysicsStatus::ok&&!count,"native last-index ignore");
        check(e::ecs_despawn(f.ecs,first)==e::ECS_OK,"remove first native slot");steps(w,1);
        check(p::physics_stats(w).bodies==2&&ray(w,{2,3,0},{2,-3,0}).entity==middle&&
              ray(w,{4,3,0},{4,-3,0}).entity==high,"last dense slot survives removal and swap");
        check(e::ecs_despawn(f.ecs,high)==e::ECS_OK,"despawn high index");
        const auto reused=spawn(f,body(p::Motion3D::static_body),sphere(.4f),{4,0,0});
        check(reused.index==high.index&&reused.generation!=high.generation,"recycle last ECS index");
        count=77;check(p::physics_query_overlap(w,query,hit,2,&count,reused).status==p::PhysicsStatus::stale&&count==77,
                       "new generation not yet in native index");
        steps(w,1);
        check(p::physics_query_overlap(w,query,hit,2,&count).status==p::PhysicsStatus::ok&&count==1&&hit[0].entity==reused&&
              p::physics_query_overlap(w,query,hit,2,&count,reused).status==p::PhysicsStatus::ok&&!count&&
              p::physics_stats(w).bodies==2&&p::physics_stats(w).core_allocated_bytes==bytes[i],
              "exact replacement generation and stable core allocation");
        p::physics_destroy(w);e::ecs_destroy(f.ecs);
    }
    check(bytes[1]-bytes[0]==(old_hash_capacity-dense_capacity)*sizeof(uint32_t),"3D direct index allocates only exact ECS capacity");
    printf("3D adaptive body index: dense=%zu sparse=%zu exact saved=%zu bytes PASS\n",bytes[0],bytes[1],bytes[1]-bytes[0]);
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
static p::Load3D load_of(const Fixture &f,e::EcsEntity ent){
    const auto *l=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,ent,f.ids.load));
    check(l,"actual sparse load");return *l;
}
static void add_load(Fixture &f,e::EcsEntity ent,const p::Load3D &load){
    check(e::ecs_add(f.ecs,ent,f.ids.load,&load)==e::ECS_OK,"queue real ECS load");
}
static void set_load(Fixture &f,e::EcsEntity ent,const p::Load3D &load){
    check(e::ecs_set(f.ecs,ent,f.ids.load,&load)==e::ECS_OK,"replace queued load");
}
static void loads(){
    auto f=fixture();auto cfg=config(2);cfg.gravity={};
    const auto a=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,0,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,5,0});
    const auto kernel=p::bullet_backend();
    check(!e::ecs_has(f.ecs,a,f.ids.load),"load is optional, no per-body component overhead");
    // Sphere I=2/5*m*r^2=.2 kg*m^2; dt=1/60 s, mass=2 kg.
    const p::Load3D launch{{120,0,0},{0,0,12},{2,0,0},{0,0,.2f}};
    add_load(f,a,launch);
    add_load(f,b,{{},{},{NAN,0,0},{}});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,kernel);check(w,"load world");
    auto r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::invalid_load&&r.entity==b&&load_of(f,a).force.x==120&&
        velocity(f,a).linear.x==0&&pose(f,a).translation.x==0&&!p::physics_stats(w).bodies,
        "invalid second load preflights before any solver mutation or consumption");
    set_load(f,b,{{},{},{80,80,0},{}});
    r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::invalid_load&&r.entity==b&&load_of(f,a).impulse.x==2,"vector magnitude, not per-axis budget");
    set_load(f,b,{});
    // A genuine load on a static body is not silently discarded.
    const auto static_body=body(p::Motion3D::static_body);
    check(e::ecs_set(f.ecs,b,f.ids.body,&static_body)==e::ECS_OK,"make second static");
    set_load(f,b,{{},{},{1,0,0},{}});
    r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::invalid_load&&r.entity==b&&load_of(f,b).impulse.x==1,"static nonzero load rejected");
    set_load(f,b,{});
    // An extra actual body exceeds capacity, with first load still queued.
    const auto c=spawn(f,static_body,sphere(.5f),{10,0,0});
    r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::capacity&&load_of(f,a).torque.z==12&&velocity(f,a).linear.x==0,"capacity refuses before load consumption");
    check(e::ecs_despawn(f.ecs,c)==e::ECS_OK,"free excess body");
    steps(w,1);
    const auto v=velocity(f,a);
    check(fabsf(v.linear.x-2.f)<.001f&&fabsf(v.angular.z-2.f)<.001f&&pose(f,a).translation.x>0,
        "real combined Bullet force/impulse and torque/angular impulse satisfy SI dynamics");
    const auto consumed=load_of(f,a);
    const s::Vec3 channels[]{consumed.force,consumed.torque,consumed.impulse,consumed.angular_impulse};
    for(const auto vec:channels)check(vec.x==0&&vec.y==0&&vec.z==0,"all committed load fields zeroed");

    steps(w,1);
    check(fabsf(velocity(f,a).linear.x-2.f)<.001f&&fabsf(velocity(f,a).angular.z-2.f)<.001f,
        "consumed load never repeats automatically");
    check(e::ecs_remove(f.ecs,a,f.ids.load)==e::ECS_OK,"remove idle sparse load");
    steps(w,1);check(fabsf(velocity(f,a).linear.x-2.f)<.001f,"no hidden load after exact component removal");
    printf("Loads: after one real tick linear=%.5f m/s angular=%.5f rad/s; all validation/consumption checks passed\n",double(v.linear.x),double(v.angular.z));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);

    f=fixture();const auto actor=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,0,0});
    // A sparse load requires body and its transitive requirements.
    e::EcsEntity raw{};check(e::ecs_spawn(f.ecs,{&f.ids.load,1},&raw)==e::ECS_OK&&
        e::ecs_has(f.ecs,raw,f.ids.body)&&e::ecs_has(f.ecs,raw,f.ids.collider)&&
        e::ecs_has(f.ecs,raw,f.scene.local),"load requires full body composition without fake shape");
    check(e::ecs_despawn(f.ecs,raw)==e::ECS_OK,"remove raw fixture");
    add_load(f,actor,launch);
    auto no_load=kernel;no_load.capabilities&=~p::physics_loads;no_load.apply_load=nullptr;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,no_load);check(w,"real backend without load capability");
    r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::unsupported&&r.entity==actor&&load_of(f,actor).impulse.x==2&&
        !p::physics_stats(w).bodies,"unsupported capability preserves queue");
    p::physics_destroy(w);
    auto bad_cfg=cfg;bad_cfg.limits.max_force=NAN;
    check(!p::physics_create(f.ecs,f.scene,f.ids,bad_cfg,kernel),"nonfinite load limit rejected");
    cfg.limits.max_force=0;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,kernel);check(w,"zero disables force only");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_load,"explicit disabled channel cannot accept force");
    set_load(f,actor,{{},{},{2,0,0},{}});
    steps(w,1);check(fabsf(velocity(f,actor).linear.x-1)<.001f,"enabled impulse channel works independently");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);

    f=fixture();cfg=config(2);
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({10,.5f,10}),{0,-.5f,0});
    const auto sleeper=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,2,0});
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,kernel);check(w,"sleep and stale load world");
    steps(w,480);
    check(fabsf(pose(f,sleeper).translation.y-.5f)<.01f&&fabsf(velocity(f,sleeper).linear.y)<.01f,"real settled body before wake");
    add_load(f,sleeper,{{},{},{0,8,0},{}});
    steps(w,1);
    check(velocity(f,sleeper).linear.y>3.7f&&pose(f,sleeper).translation.y>.55f,"real load wakes settled body and rises");
    set_load(f,sleeper,{{},{},{0,8,0},{}});
    check(e::ecs_despawn(f.ecs,sleeper)==e::ECS_OK,"despawn queued load");
    const auto next=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,3,0});
    check(next.index==sleeper.index&&next.generation!=sleeper.generation&&!e::ecs_has(f.ecs,next,f.ids.load),
        "recycled entity never inherits old sparse load");
    steps(w,1);
    check(pose(f,next).translation.y<3&&velocity(f,next).linear.y<0&&e::ecs_alive(f.ecs,floor),"no impulse replay across ECS generations");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static bool refuse_second_load(void *ctx,uint32_t slot,const p::Load3D &load){
    return slot!=1&&p::bullet_backend().apply_load(ctx,slot,load);
}
static void load_failure(){
    auto f=fixture();auto cfg=config(2);cfg.gravity={};
    const auto a=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,0,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{0,5,0});
    const p::Load3D request{{},{},{2,0,0},{}};
    add_load(f,a,request);add_load(f,b,request);
    auto backend=p::bullet_backend();backend.apply_load=refuse_second_load;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"injected actual second load failure");
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&
        velocity(f,a).linear.x==0&&velocity(f,b).linear.x==0&&load_of(f,a).impulse.x==2&&load_of(f,b).impulse.x==2,
        "partially applied backend loads cannot leak into ECS or consume either request");
    p::physics_destroy(w);
    backend=p::bullet_backend();backend.read=invalid_second_read;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"injected output fault after both actual loads and solve");
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&load_of(f,a).impulse.x==2&&load_of(f,b).impulse.x==2&&
        velocity(f,a).linear.x==0&&pose(f,a).translation.x==0,"output fault preserves all loads and ECS state");
    p::physics_destroy(w);
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"reinitialize from committed ECS and intact requests");
    steps(w,1);check(fabsf(velocity(f,a).linear.x-1)<.001f&&fabsf(velocity(f,b).linear.x-1)<.001f&&
        load_of(f,a).impulse.x==0&&load_of(f,b).impulse.x==0,"retry actual loads once on restored backend");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
static void sleeping_support_edits(){
    auto f=fixture();auto cfg=config(5);
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({2,.5f,2}),{0,-.5f,0});
    const auto other_floor=spawn(f,body(p::Motion3D::static_body),box({2,.5f,2}),{15,-.5f,0});
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{0,3,0});
    const auto distant=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{15,3,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"primitive waking world");steps(w,480);
    check(fabsf(pose(f,ball).translation.y-.3f)<.03f&&fabsf(pose(f,distant).translation.y-.3f)<.03f,"both balls settled and sleeping");
    auto moved=pose(f,floor);moved.translation.y=-2.5f;
    check(e::ecs_set(f.ecs,floor,f.scene.local,&moved)==e::ECS_OK,"move static support away");steps(w,1);
    check(velocity(f,ball).linear.y<-.1f&&fabsf(velocity(f,distant).linear.y)<.001f&&fabsf(pose(f,distant).translation.y-.3f)<.03f,"local old support move wakes actual falling ball only");
    steps(w,480);check(fabsf(pose(f,ball).translation.y+1.7f)<.03f,"ball rests on moved support");
    check(e::ecs_despawn(f.ecs,floor)==e::ECS_OK,"remove primitive support");steps(w,1);
    check(velocity(f,ball).linear.y<-.1f&&ray(w,{15,2,0},{15,-1,0}).entity==distant,"local support removal wakes actual falling ball");
    check(e::ecs_despawn(f.ecs,other_floor)==e::ECS_OK,"remove distant support");steps(w,1);
    check(velocity(f,distant).linear.y<-.1f,"later independent support removal wakes its own body");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
int main(){registration_capacity();validated_descriptor_reuse();sleeping_support_edits();collision();capacity();malformed_binding();hash_and_capabilities();adaptive_body_index();shapes_damping_and_filters();atomic_outputs();backend_failure();loads();load_failure();puts("Physics real Bullet backend PASS");}
