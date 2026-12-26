#include "test_fixture.hpp"

namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::PhysicsConfig joint_config(uint32_t bodies,uint32_t joints){auto c=config(bodies);c.max_constraints=joints;c.max_constraint_anchor=8;return c;}
p::Constraint3D point(s::Vec3 a={},s::Vec3 b={},bool collide=false){p::Constraint3D c{};c.kind=p::ConstraintKind3D::point;c.anchor_a=a;c.anchor_b=b;c.collide_connected=collide;return c;}
e::EcsEntity joint(Fixture &f,const p::Constraint3D &params,e::EcsEntity a,e::EcsEntity b){
    e::EcsEntity entity{};check(e::ecs_spawn(f.ecs,{&f.ids.constraint,1},&entity)==e::ECS_OK&&e::ecs_has(f.ecs,entity,f.ids.constraint_bodies)&&
        !e::ecs_has(f.ecs,entity,f.ids.body)&&!e::ecs_has(f.ecs,entity,f.scene.local),"constraint is independent ECS entity with required native relation only");
    const p::ConstraintBodies3D def{a,b};
    check(e::ecs_set(f.ecs,entity,f.ids.constraint,&params)==e::ECS_OK&&e::ecs_set(f.ecs,entity,f.ids.constraint_bodies,&def)==e::ECS_OK,"explicit local frames and endpoint relation");return entity;
}
void rewire(Fixture &f,e::EcsEntity entity,e::EcsEntity a,e::EcsEntity b){const p::ConstraintBodies3D relation{a,b};check(e::ecs_set(f.ecs,entity,f.ids.constraint_bodies,&relation)==e::ECS_OK,"explicit relation update");}
float distance(s::Vec3 a,s::Vec3 b){const float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;return sqrtf(x*x+y*y+z*z);}
s::Vec3 world_anchor(const Fixture &f,e::EcsEntity entity,s::Vec3 anchor){s::Matrix4 m{};check(s::transform_matrix(pose(f,entity),&m),"real committed transform matrix");return s::transform_point(m,anchor);}
void schema_reflection(){
    namespace schema=veingine::schema;
    const auto &desc=p::constraint_schema();check(schema::schema_valid(desc)&&!schema::schema_default_valid(desc)&&desc.storage.storage==e::ECS_SPARSE,"invalid implicit joint default, sparse shared physical schema");
    auto source=point({1,0,0},{-1,0,0},true);source.kind=p::ConstraintKind3D::fixed;source.rotation_a={0,0,1,1};
    size_t size=0;uint8_t wire[128]{};p::Constraint3D restored{};
    check(schema::schema_wire_size(desc,&size)&&size==61&&schema::schema_value_valid(desc,&source)&&schema::schema_wire_encode(desc,&source,wire,size)&&
        schema::schema_wire_decode(desc,wire,size,&restored)&&schema::schema_value_valid(desc,&restored)&&restored.kind==source.kind&&restored.collide_connected&&
        restored.anchor_a.x==1&&restored.anchor_b.x==-1&&restored.rotation_a.z==1&&restored.rotation_a.w==1,"shared canonical physical fields roundtrip, excludes world-local endpoint handles");
    wire[4]=2;check(!schema::schema_wire_decode(desc,wire,size,&restored),"invalid boolean wire rejected");
}
void actual_joints(bool batch){
    auto f=fixture();auto cfg=joint_config(2,1);if(batch)cfg.solver_partition=p::SolverPartition3D::single_batch_with_constraints;const auto anchor=spawn(f,body(p::Motion3D::static_body),sphere(.2f),{0,4,0});
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{2,4,0});
    auto params=point({}, {-2,0,0});const auto hinge=joint(f,params,anchor,ball);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual point pendulum world");
    steps(w,60);const float err=distance(world_anchor(f,anchor,params.anchor_a),world_anchor(f,ball,params.anchor_b));
    check(err<.08f&&pose(f,ball).translation.y<3.8f&&fabsf(pose(f,ball).rotation.z)>.1f&&p::physics_stats(w).constraints==1,"real point-to-point local anchors hold while body swings/rotates under gravity");
    // Replace joint with fixed local frames (authored quaternion can be non-unit).
    params.kind=p::ConstraintKind3D::fixed;params.anchor_a={1,0,0};params.anchor_b={};params.rotation_a={0,0,1,1};
    check(e::ecs_set(f.ecs,hinge,f.ids.constraint,&params)==e::ECS_OK,"point-to-fixed edit");
    steps(w,360);const auto fixed_pose=pose(f,ball);const auto fixed_velocity=velocity(f,ball);
    const float fixed_error=distance(world_anchor(f,anchor,params.anchor_a),fixed_pose.translation);
    check(fixed_error<.025f&&fabsf(fabsf(fixed_pose.rotation.z)-.70710678f)<.025f&&fabsf(fabsf(fixed_pose.rotation.w)-.70710678f)<.025f&&
        fabsf(fixed_velocity.angular.z)<.02f,"actual fixed joint aligns local frames and holds against gravity");
    // Once sleeping/resting, removing support must wake dynamic body.
    check(e::ecs_remove(f.ecs,hinge,f.ids.constraint)==e::ECS_OK,"remove actual fixed constraint component");steps(w,1);
    check(p::physics_stats(w).constraints==0&&velocity(f,ball).linear.y<-.1f&&pose(f,ball).translation.y<fixed_pose.translation.y,"detached resting body falls; no hidden joint or stale pointer");
    printf("Real joints: point anchor error=%.5fm, fixed anchor error=%.5fm, detached vy=%.5fm/s\n",double(err),double(fixed_error),double(velocity(f,ball).linear.y));
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void dynamic_pair(bool batch){
    auto f=fixture();auto cfg=joint_config(2,1);cfg.gravity={};if(batch)cfg.solver_partition=p::SolverPartition3D::single_batch_with_constraints;
    const auto a=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-1,0,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{1,0,0});
    auto params=point({1,0,0},{-1,0,0});params.kind=p::ConstraintKind3D::fixed;
    joint(f,params,a,b);
    const p::Load3D impulse{{},{},{0,4,0},{}};
    check(e::ecs_add(f.ecs,a,f.ids.load,&impulse)==e::ECS_OK,"apply real impulse to one of two dynamic constrained bodies");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"dynamic-dynamic constraint world");
    steps(w,60);const auto va=velocity(f,a),vb=velocity(f,b);
    const auto error=distance(world_anchor(f,a,params.anchor_a),world_anchor(f,b,params.anchor_b));
    check(error<.03f&&pose(f,a).translation.y>.1f&&pose(f,b).translation.y>.1f&&fabsf(va.linear.y+vb.linear.y-2)<.02f,
        "real joint transfers motion to second dynamic body and preserves total linear momentum");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
bool count_contact(void *opaque,const p::PhysicsContact3D &){++*static_cast<uint32_t *>(opaque);return true;}
uint32_t raw_contacts(p::PhysicsWorld *w){uint32_t n=0;check(p::physics_visit_contacts(w,count_contact,&n).status==p::PhysicsStatus::ok,"actual raw contacts");return n;}
void collision_policy(bool batch){
    auto f=fixture();auto cfg=joint_config(2,2);cfg.gravity={};cfg.max_contact_pairs=1;if(batch)cfg.solver_partition=p::SolverPartition3D::single_batch_with_constraints;
    const auto a=spawn(f,body(p::Motion3D::static_body),sphere(.5f),{0,0,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.5f),{.9f,0,0});
    auto params=point({.9f,0,0});const auto j=joint(f,params,a,b);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"connected collision policy world");
    steps(w,1);check(raw_contacts(w)==0&&p::physics_stats(w).contact_pairs==0,"joint explicitly disables actual overlapping body collision");
    params.collide_connected=true;check(e::ecs_set(f.ecs,j,f.ids.constraint,&params)==e::ECS_OK,"enable connected collisions");
    steps(w,1);check(raw_contacts(w)>0&&p::physics_stats(w).contact_pairs==1,"authored collision policy change enables actual solver contact");
    params.collide_connected=false;check(e::ecs_set(f.ecs,j,f.ids.constraint,&params)==e::ECS_OK,"disable again");
    steps(w,1);check(raw_contacts(w)==0&&p::physics_stats(w).contact_pairs==0,"disabling removes old collision manifold and lifecycle pair");
    const auto second=joint(f,params,a,b);steps(w,1);
    check(e::ecs_despawn(f.ecs,j)==e::ECS_OK,"remove one of two actual collision-disabled joints");steps(w,1);
    check(raw_contacts(w)==0&&p::physics_stats(w).constraints==1,"one remaining disabled joint still excludes collisions");
    check(e::ecs_despawn(f.ecs,second)==e::ECS_OK,"remove remaining joint");steps(w,1);
    check(raw_contacts(w)>0,"last removed disabling joint restores overlapping collision");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
// Instrument only actual backend operations, never substitute a fake solver.
struct ProbeSlot {uint32_t a{},b{};bool active{};};
struct Probe {ProbeSlot joints[8]{};uint32_t body_add{},body_remove{},joint_add{},joint_remove{};bool fail_add{},fail_remove{};} probe;
bool add_body(void *ctx,uint32_t slot,const p::RigidBody3D &body_def,const p::Collider3D &shape,const p::BodyState3D &state,bool sensor){++probe.body_add;return p::bullet_backend().add(ctx,slot,body_def,shape,state,sensor);}
void remove_body(void *ctx,uint32_t slot){
    for(const auto &j:probe.joints)check(!j.active||(j.a!=slot&&j.b!=slot),"no native body removed with an active constraint reference");
    ++probe.body_remove;p::bullet_backend().remove(ctx,slot);
}
bool add_joint(void *ctx,uint32_t slot,uint32_t a,uint32_t b,const p::Constraint3D &params){
    check(slot<8&&!probe.joints[slot].active,"unique native constraint slot");
    ++probe.joint_add;if(probe.fail_add&&probe.joint_add==2)return false;
    if(!p::bullet_backend().add_constraint(ctx,slot,a,b,params))return false;
    probe.joints[slot]={a,b,true};return true;
}
bool remove_joint(void *ctx,uint32_t slot){
    check(slot<8&&probe.joints[slot].active,"remove exact occupied joint slot once");++probe.joint_remove;
    if(probe.fail_remove&&probe.joint_remove==2)return false;
    if(!p::bullet_backend().remove_constraint(ctx,slot))return false;
    probe.joints[slot]={};return true;
}
p::Backend3D observed_backend(){probe={};auto b=p::bullet_backend();b.add=add_body;b.remove=remove_body;b.add_constraint=add_joint;b.remove_constraint=remove_joint;return b;}
void lifecycle(){
    auto f=fixture();auto cfg=joint_config(2,1);cfg.gravity={};
    const auto a=spawn(f,body(p::Motion3D::static_body),sphere(.2f),{0,0,0});
    auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{1,0,0});const auto params=point({1,0,0});
    const auto entity=joint(f,params,a,b);auto backend=observed_backend();
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"observed actual lifecycle");
    const auto bytes=p::physics_stats(w).core_allocated_bytes;steps(w,2);check(probe.body_add==2&&probe.joint_add==1&&probe.joint_remove==0,"unchanged joint not rebuilt per tick");
    auto transform=pose(f,b);transform.translation.x=1.01f;check(e::ecs_set(f.ecs,b,f.scene.local,&transform)==e::ECS_OK,"pose-only edit");steps(w,1);
    check(probe.joint_add==1&&probe.body_remove==0,"pose edit retains actual native joint");
    auto heavier=body(p::Motion3D::dynamic_body);heavier.mass=3;
    check(e::ecs_set(f.ecs,b,f.ids.body,&heavier)==e::ECS_OK,"replace actual body object via authored mass");steps(w,1);
    check(probe.joint_remove==1&&probe.body_remove==1&&probe.joint_add==2&&probe.body_add==3&&p::physics_stats(w).constraints==1,"joint retired before replaced body, recreated exactly once");
    check(e::ecs_despawn(f.ecs,b)==e::ECS_OK,"despawn constrained endpoint");const auto previous=b;
    b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{1,0,0});check(b.index==previous.index&&b.generation!=previous.generation,"actual reused exact endpoint index");
    steps(w,1);check(p::physics_stats(w).constraints==0&&p::physics_stats(w).orphaned_constraints==1&&probe.joint_remove==2&&probe.joint_add==2,"stale generation detaches and never silently rebinds");
    rewire(f,entity,a,b);steps(w,1);check(probe.joint_add==3&&p::physics_stats(w).orphaned_constraints==0,"explicit generation rewire creates joint");
    check(e::ecs_remove(f.ecs,b,f.ids.body)==e::ECS_OK,"remove body while entity alive");steps(w,1);
    check(p::physics_stats(w).orphaned_constraints==1&&probe.joint_remove==3,"missing body detaches but authored relation retained");
    check(e::ecs_add(f.ecs,b,f.ids.body,&heavier)==e::ECS_OK,"restore exact original body relation");steps(w,1);
    check(p::physics_stats(w).constraints==1&&p::physics_stats(w).orphaned_constraints==0&&probe.joint_add==4,"restored same generation reactivates joint");
    check(e::ecs_despawn(f.ecs,entity)==e::ECS_OK,"remove actual joint entity");const auto next=joint(f,params,a,b);
    check(next.index==entity.index&&next.generation!=entity.generation,"joint entity reuse");steps(w,1);
    check(probe.joint_remove==4&&probe.joint_add==5&&p::physics_stats(w).constraints==1&&p::physics_stats(w).core_allocated_bytes==bytes,"constraint slot reused, not old joint identity, fixed allocation");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void preflight_failure(){
    auto f=fixture();auto cfg=joint_config(3,1);auto backend=observed_backend();
    const auto a=spawn(f,body(p::Motion3D::static_body),sphere(.2f),{0,4,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{1,4,0});
    const auto c=spawn(f,body(p::Motion3D::static_body),sphere(.2f),{3,4,0});
    const auto params=point({1,0,0});const auto first=joint(f,params,a,b);const auto second=joint(f,params,c,b);
    const p::Load3D load{{2,0,0},{},{},{}};check(e::ecs_add(f.ecs,b,f.ids.load,&load)==e::ECS_OK,"queued load");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"preflight fixture");
    check(p::physics_step(w).status==p::PhysicsStatus::constraint_capacity&&!probe.body_add&&!probe.joint_add&&!p::physics_stats(w).faulted&&pose(f,b).translation.y==4,"constraint capacity preflight no backend mutation");
    check(e::ecs_despawn(f.ecs,second)==e::ECS_OK,"remove excess joint");
    rewire(f,first,a,a);check(p::physics_step(w).status==p::PhysicsStatus::invalid_constraint&&!probe.body_add,"reject self relation");
    rewire(f,first,a,c);check(p::physics_step(w).status==p::PhysicsStatus::invalid_constraint&&!probe.body_add,"reject two nondynamic endpoints");
    rewire(f,first,a,{UINT32_MAX,1});check(p::physics_step(w).status==p::PhysicsStatus::invalid_constraint&&!probe.body_add,"reject impossible endpoint index");
    rewire(f,first,a,b);auto malformed=params;malformed.anchor_a={8,8,0};
    check(e::ecs_set(f.ecs,first,f.ids.constraint,&malformed)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_constraint&&!probe.body_add,"explicit anchor magnitude budget");
    malformed=params;malformed.rotation_a={0,0,1,1};
    check(e::ecs_set(f.ecs,first,f.ids.constraint,&malformed)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_constraint,"point rejects ignored nonidentity frame");
    malformed=params;malformed.kind=p::ConstraintKind3D::fixed;malformed.rotation_a={0,0,0,0};
    check(e::ecs_set(f.ecs,first,f.ids.constraint,&malformed)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_constraint,"fixed rejects zero quaternion");
    malformed=params;*reinterpret_cast<unsigned char *>(&malformed.collide_connected)=2;
    check(e::ecs_set(f.ecs,first,f.ids.constraint,&malformed)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_constraint,"malformed native bool rejected without typed load");
    const auto *pending=static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,b,f.ids.load));check(pending&&pending->force.x==2,"all rejected preflights preserve load");
    check(e::ecs_set(f.ecs,first,f.ids.constraint,&params)==e::ECS_OK,"correct authored constraint");steps(w,1);
    check(p::physics_stats(w).constraints==1&&probe.body_add==3&&probe.joint_add==1,"valid retry creates bodies and joint once");p::physics_destroy(w);
    cfg.max_constraints=0;cfg.max_constraint_anchor=0;w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"disabled joint mode");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported,"disabled mode cannot silently ignore authored joint");p::physics_destroy(w);
    cfg.max_constraints=1;cfg.max_constraint_anchor=8;auto no_joint=p::bullet_backend();no_joint.capabilities&=~(p::physics_constraints|p::physics_single_batch);no_joint.add_constraint=nullptr;no_joint.remove_constraint=nullptr;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,no_joint),"joint capacity requires backend capability");
    cfg.solver_partition=p::SolverPartition3D::single_batch_with_constraints;auto no_batch=p::bullet_backend();no_batch.capabilities&=~p::physics_single_batch;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,no_batch),"explicit partition policy needs backend capability");
    auto bad_partition=cfg;bad_partition.solver_partition=static_cast<p::SolverPartition3D>(255);check(!p::physics_create(f.ecs,f.scene,f.ids,bad_partition,p::bullet_backend()),"invalid partition policy rejected");
    auto partial=p::bullet_backend();partial.remove_constraint=nullptr;check(!p::physics_backend_valid(partial),"incomplete joint callback table rejected");e::ecs_destroy(f.ecs);
}
void backend_failure(){
    auto f=fixture();auto cfg=joint_config(3,2);
    const auto a=spawn(f,body(p::Motion3D::static_body),sphere(.2f),{0,4,0});
    const auto b=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{1,4,0});
    const auto c=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-1,4,0});
    const auto first=joint(f,point({1,0,0}),a,b);const auto second=joint(f,point({-1,0,0}),a,c);
    const p::Load3D load{{2,0,0},{},{},{}};check(e::ecs_add(f.ecs,b,f.ids.load,&load)==e::ECS_OK,"pending load retained on backend failure");
    auto backend=observed_backend();probe.fail_add=true;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"actual second add fault fixture");
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&probe.joint_add==2&&pose(f,b).translation.y==4&&velocity(f,b).linear.x==0&&
        static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,b,f.ids.load))->force.x==2,"failed second native joint add preserves ECS/loads");p::physics_destroy(w);
    backend=observed_backend();w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"recreate after partial joint add");steps(w,1);
    check(p::physics_stats(w).constraints==2&&probe.joint_add==2&&static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,b,f.ids.load))->force.x==0,"actual retry commits pending load once");
    check(e::ecs_set(f.ecs,b,f.ids.load,&load)==e::ECS_OK&&e::ecs_despawn(f.ecs,a)==e::ECS_OK,"despawn common actual endpoint with queued load");probe.fail_remove=true;
    const auto before=pose(f,b);check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&probe.joint_remove==2&&probe.body_remove==0&&
        pose(f,b).translation.y==before.translation.y&&static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,b,f.ids.load))->force.x==2,"failed second native retirement prevents any body destruction and ECS publication");
    p::physics_destroy(w);check(e::ecs_alive(f.ecs,first)&&e::ecs_alive(f.ecs,second),"fault did not destroy authored relation entities");e::ecs_destroy(f.ecs);
}
}
int main(){schema_reflection();actual_joints(false);actual_joints(true);dynamic_pair(false);dynamic_pair(true);collision_policy(false);collision_policy(true);lifecycle();preflight_failure();backend_failure();puts("Physics actual constraints PASS");}
