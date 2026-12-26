#include "mesh_test_fixture.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
p::Collider3D compound(){return {p::Shape3D::compound,{},0};}
p::PhysicsConfig compound_config(uint32_t bodies,uint32_t roots,uint32_t children,uint32_t per_root){
    auto cfg=config(bodies);cfg.compounds={roots,children,per_root};return cfg;
}
e::EcsEntity child(Fixture &f,e::EcsEntity root,p::Collider3D collider,s::Vec3 at,s::Quaternion rotation={0,0,0,1}){
    e::EcsEntity entity{};check(e::ecs_spawn(f.ecs,{&f.ids.compound_child,1},&entity)==e::ECS_OK&&
        e::ecs_has(f.ecs,entity,f.ids.collider)&&e::ecs_has(f.ecs,entity,f.scene.local)&&e::ecs_has(f.ecs,entity,f.scene.parent)&&
        !e::ecs_has(f.ecs,entity,f.ids.body)&&!e::ecs_has(f.ecs,entity,f.ids.velocity),"tag requires collider/local pose, not an independent body");
    const s::Transform local{at,rotation,{1,1,1}};const s::Parent parent{root};
    check(e::ecs_set(f.ecs,entity,f.ids.collider,&collider)==e::ECS_OK&&e::ecs_set(f.ecs,entity,f.scene.local,&local)==e::ECS_OK&&
        e::ecs_set(f.ecs,entity,f.scene.parent,&parent)==e::ECS_OK,"authored collider/local pose/native scene relation");return entity;
}
void reparent(Fixture &f,e::EcsEntity entity,e::EcsEntity root){
    const s::Parent parent{root};check(e::ecs_set(f.ecs,entity,f.scene.parent,&parent)==e::ECS_OK,"explicit scene parent edit");
}
struct CompoundProbe {
    uint32_t adds{},counts[32]{},mesh_slot_count{},mesh_slots[32]{};
    bool fail_second{};
};
CompoundProbe compounds;
bool add_compound(void *ctx,uint32_t slot,const p::RigidBody3D &body,const p::BodyState3D &state,const p::BackendCompoundChild3D *children,uint32_t count,bool sensor){
    const uint32_t n=compounds.adds++;if(n<32)compounds.counts[n]=count;
    for(uint32_t i=0;i<count;++i)if(children[i].mesh){
        if(compounds.mesh_slot_count<32)compounds.mesh_slots[compounds.mesh_slot_count++]=children[i].mesh_slot;
    }
    if(compounds.fail_second&&n==1)return false;
    return p::bullet_backend().add_compound(ctx,slot,body,state,children,count,sensor);
}
p::Backend3D compound_backend(){
    compounds={};auto result=backend();result.add_compound=add_compound;return result;
}
struct Touch {e::EcsEntity root,ball,gap;uint32_t count{},gap_count{};};
bool contact(void *opaque,const p::PhysicsContact3D &point){
    auto &t=*static_cast<Touch *>(opaque);
    if((point.a==t.root&&point.b==t.ball)||(point.b==t.root&&point.a==t.ball))++t.count;
    if((point.a==t.root&&point.b==t.gap)||(point.b==t.root&&point.a==t.gap))++t.gap_count;
    return true;
}
void real_composition_edits(){
    auto f=fixture();const auto root=spawn(f,body(p::Motion3D::static_body),compound(),{0,0,0});
    const auto left=child(f,root,box({.8f,.25f,.6f}),{-2,0,0});
    const auto right=child(f,root,{p::Shape3D::capsule_y,{.25f,.7f,0},0},{2,0,0},{0,0,.70710678f,.70710678f});
    const auto resting=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-2,3,0});
    const auto gap=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{0,3,0});
    auto cfg=compound_config(3,1,2,2);cfg.max_contact_pairs=3;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"actual compound world");
    steps(w,1);const auto st=p::physics_stats(w);
    check(st.bodies==3&&st.compounds==1&&st.compound_children==2&&compounds.adds==1&&compounds.counts[0]==2,
        "one real root body, two native children, no extra rigid bodies");
    check(ray(w,{-2.4f,3,0},{-2.4f,-1,0}).entity==root&&!ray(w,{0,2,.4f},{0,-1,.4f}).hit,"real separated child volumes and miss in intervening gap");
    const auto r=ray(w,{2.6f,3,0},{2.6f,-1,0});
    check(r.hit&&r.entity==root&&fabsf(r.position.y-.25f)<.03f&&!ray(w,{2,3,.4f},{2,-1,.4f}).hit,"local rotation gives actual horizontal capsule");
    steps(w,179);check(fabsf(pose(f,resting).translation.y-.55f)<.03f&&pose(f,gap).translation.y<-10,"sphere rests on real child; gap falls through");
    Touch touches{root,resting,gap};check(p::physics_visit_contacts(w,contact,&touches).status==p::PhysicsStatus::ok&&touches.count&&!touches.gap_count,"actual compound contact reports root entity");
    check(e::ecs_despawn(f.ecs,gap)==e::ECS_OK,"remove gap body");steps(w,300);
    auto local=pose(f,left);local.translation.y=-2;
    check(e::ecs_set(f.ecs,left,f.scene.local,&local)==e::ECS_OK,"local child edit only");steps(w,1);
    check(compounds.adds==2&&velocity(f,resting).linear.y<-.1f,"child edit rebuilds root and wakes actual sleeping neighbour");
    check(ray(w,{-2.4f,3,0},{-2.4f,-3,0}).entity==root&&fabsf(ray(w,{-2.4f,3,0},{-2.4f,-3,0}).position.y+1.75f)<.03f,"actual changed local child geometry");
    steps(w,180);check(fabsf(pose(f,resting).translation.y+1.45f)<.03f,"real body rests on relocated child");
    check(e::ecs_despawn(f.ecs,left)==e::ECS_OK,"remove only left child");steps(w,1);
    check(compounds.adds==3&&p::physics_stats(w).compound_children==1&&velocity(f,resting).linear.y<-.1f&&
        !ray(w,{-2.4f,3,0},{-2.4f,-3,0}).hit&&ray(w,{2.6f,3,0},{2.6f,-1,0}).entity==root,"remaining native child still exists");
    check(e::ecs_despawn(f.ecs,root)==e::ECS_OK,"remove compound root");steps(w,1);
    check(p::physics_stats(w).orphaned_compound_children==1&&p::physics_stats(w).compounds==0&&!ray(w,{2.6f,3,0},{2.6f,-1,0}).hit,"orphan child remains ECS-only");
    const auto reused=spawn(f,body(p::Motion3D::static_body),compound(),{8,0,0});
    // The particular recycled index is not required: the orphan still has
    // the old generation and cannot be considered a child of a new root.
    const auto assigned=child(f,reused,box({.3f,.3f,.3f}),{0,0,0});steps(w,1);
    check(p::physics_stats(w).compound_children==1&&p::physics_stats(w).orphaned_compound_children==1,"only new explicitly linked child");
    reparent(f,right,reused);steps(w,1);check(p::physics_stats(w).compound_children==2&&!p::physics_stats(w).orphaned_compound_children&&
        ray(w,{10.6f,3,0},{10.6f,-1,0}).entity==reused,"explicit reparent activates orphan shape in new root");
    check(e::ecs_alive(f.ecs,assigned),"actual linked child preserved");
    printf("Compound real gap, rotated capsule top y=%.5f, sleeping support edit/orphan rebind passed\n",r.position.y);
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
constexpr char tetra[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
constexpr char wider[]="v 0 0 0\nv 2 0 0\nv 0 2 0\nv 0 0 2\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
e::EcsEntity hull_child(Fixture &f,e::EcsEntity root,const p::MeshColliderSource3D &src,s::Vec3 at){
    const auto entity=child(f,root,{p::Shape3D::convex_mesh,{},0},at);
    check(e::ecs_add(f.ecs,entity,f.ids.mesh_source,&src)==e::ECS_OK&&!e::ecs_has(f.ecs,entity,f.ids.body),"mesh source on marked child does not require independent body");return entity;
}
void shared_asset_and_joint(){
    auto f=fixture();const auto as=assets();const auto h=request_mesh(as,"tetra.obj",tetra,sizeof(tetra)-1);const auto src=source("tetra.obj",h);
    const auto direct=spawn_mesh(f,src,{p::Shape3D::convex_mesh,{},0},{0,0,0});
    const auto first=spawn(f,body(p::Motion3D::static_body),compound(),{5,0,0});
    const auto second=spawn(f,body(p::Motion3D::static_body),compound(),{12,0,0});
    const auto a=hull_child(f,first,src,{0,0,0}),b=hull_child(f,first,src,{3,0,0}),c=hull_child(f,second,src,{0,0,0});
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{5,4,0});
    p::Constraint3D params{};params.kind=p::ConstraintKind3D::fixed;params.anchor_a={0,4,0};
    const p::ConstraintBodies3D endpoints{first,ball};e::EcsEntity joint{};
    check(e::ecs_spawn(f.ecs,{&f.ids.constraint,1},&joint)==e::ECS_OK&&e::ecs_set(f.ecs,joint,f.ids.constraint,&params)==e::ECS_OK&&
          e::ecs_set(f.ecs,joint,f.ids.constraint_bodies,&endpoints)==e::ECS_OK,"actual compound root joint");
    auto cfg=mesh_config(as,4,1);cfg.compounds={2,4,2};cfg.max_constraints=1;cfg.max_constraint_anchor=8;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"actual shared compound mesh world");observed.require_joint_retired=true;
    steps(w,120);const auto st=p::physics_stats(w);
    check(st.mesh_shapes==1&&st.convex_shapes==1&&st.compounds==2&&st.compound_children==3&&observed.adds==1&&compounds.adds==2&&compounds.mesh_slot_count==3,
        "one exact native mesh shape shared across standalone and 3 child references");
    for(uint32_t i=0;i<compounds.mesh_slot_count;++i)check(compounds.mesh_slots[i]==observed.slots[0],"actual native shared shape slot");
    check(ray(w,{.2f,3,.2f},{.2f,-1,.2f}).entity==direct&&ray(w,{8.2f,3,.2f},{8.2f,-1,.2f}).entity==first&&
        ray(w,{12.2f,3,.2f},{12.2f,-1,.2f}).entity==second&&!ray(w,{8.8f,3,.8f},{8.8f,-1,.8f}).hit,"actual shared non-box child hull rays");
    check(a::asset_reload_memory(as.server,h,wider,sizeof(wider)-1)==a::ASSET_OK,"pending reload common CPU asset");steps(w,1);
    check(observed.adds==1&&compounds.adds==2,"no rebuild while old revision ready");pump(as);steps(w,120);
    check(observed.adds==2&&compounds.adds==4&&observed.joints_added==2&&observed.joints_removed==1&&fabsf(pose(f,ball).translation.y-4)<.02f&&
        ray(w,{8.8f,3,.8f},{8.8f,-1,.8f}).entity==first&&ray(w,{12.8f,3,.8f},{12.8f,-1,.8f}).entity==second,
        "exact revision rebuild of all referring roots, actual joint survives");
    check(e::ecs_despawn(f.ecs,direct)==e::ECS_OK,"remove standalone ref");observed.require_joint_retired=false;steps(w,1);
    check(p::physics_stats(w).mesh_shapes==1&&ray(w,{8.8f,3,.8f},{8.8f,-1,.8f}).entity==first,"compound owns shared shape after standalone removed");
    check(e::ecs_despawn(f.ecs,first)==e::ECS_OK,"remove joint root");observed.require_joint_retired=true;steps(w,1);
    check(p::physics_stats(w).orphaned_compound_children==2&&observed.joints_removed==2&&velocity(f,ball).linear.y<-.1f&&
        ray(w,{12.8f,3,.8f},{12.8f,-1,.8f}).entity==second&&p::physics_stats(w).mesh_shapes==1,"last other root retains native hull after removal of two child refs");
    check(a::asset_release(as.server,h)==a::ASSET_OK,"release source caller ownership");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!p::physics_stats(w).faulted&&ray(w,{12.8f,3,.8f},{12.8f,-1,.8f}).entity==second,"stale active source fails preflight, actual BVH safe");
    check(e::ecs_despawn(f.ecs,second)==e::ECS_OK,"orphan final mesh child despite stale source");steps(w,1);
    check(p::physics_stats(w).orphaned_compound_children==3&&!p::physics_stats(w).mesh_shapes&&e::ecs_alive(f.ecs,a)&&e::ecs_alive(f.ecs,b)&&e::ecs_alive(f.ecs,c),
        "all native shared geometry released, stale orphan references inactive");
    p::physics_destroy(w);check(!a::asset_stats(as.server).payload_bytes,"source allocations gone");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void dynamic_compound(){
    auto f=fixture();auto cfg=compound_config(2,1,2,2);
    const auto floor=spawn(f,body(p::Motion3D::static_body),box({10,.5f,10}),{0,-.5f,0});
    const auto root=spawn(f,body(p::Motion3D::dynamic_body),compound(),{0,3,0});
    child(f,root,box({.4f,.3f,.4f}),{-1.2f,0,0});child(f,root,box({.4f,.3f,.4f}),{1.2f,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual dynamic compound on floor");steps(w,240);
    const auto resting=pose(f,root);check(fabsf(resting.translation.y-.3f)<.04f&&fabsf(velocity(f,root).linear.y)<.05f,"dynamic compound rests on actual child geometry");
    check(ray(w,{0,3,0},{0,-1,0}).entity==floor&&ray(w,{1.2f,3,0},{1.2f,-1,0}).entity==root,"dynamic root gap and actual child");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();cfg=compound_config(1,1,2,2);cfg.gravity={};
    const auto rotor=spawn(f,body(p::Motion3D::dynamic_body),compound(),{0,1,0});
    child(f,rotor,sphere(.3f),{-1.2f,0,0});child(f,rotor,sphere(.3f),{1.2f,0,0});
    const p::Load3D spin{{},{},{},{0,0,1}};
    check(e::ecs_add(f.ecs,rotor,f.ids.load,&spin)==e::ECS_OK,"real angular impulse");
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"real compound inertia");steps(w,60);
    const auto moved=pose(f,rotor);const auto vel=velocity(f,rotor);
    check(fabsf(moved.rotation.z)>.1f&&vel.angular.z>.1f&&vel.angular.z<3.f,"actual finite compound inertia and rotation");
    s::Matrix4 mat{};check(s::transform_matrix(moved,&mat),"committed root matrix");
    const auto left=s::transform_point(mat,{-1.2f,0,0}),right=s::transform_point(mat,{1.2f,0,0});
    check(ray(w,{left.x,left.y,3},{left.x,left.y,-3}).entity==rotor&&ray(w,{right.x,right.y,3},{right.x,right.y,-3}).entity==rotor&&
        !ray(w,{0,1,3},{0,1,-3}).hit,"actual compound children rotate with root frame, gap stays empty");
    printf("Compound actual dynamic support y=%.5f angular velocity=%.5f rad/s\n",resting.translation.y,vel.angular.z);
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void budgets_and_invalid(){
    auto f=fixture();const auto root=spawn(f,body(p::Motion3D::dynamic_body),compound(),{0,0,0});
    auto cfg=compound_config(2,1,2,1);cfg.gravity={};
    auto no_compound=p::bullet_backend();no_compound.capabilities&=~p::physics_compound;no_compound.add_compound=nullptr;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,no_compound),"configured compound requires backend capability");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,config(2),compound_backend());check(w,"disabled compound world");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!compounds.adds,"no implicit compound shape when disabled");p::physics_destroy(w);
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"bounded compound world");
    const p::Load3D impulse{{},{},{2,0,0},{}};
    check(e::ecs_add(f.ecs,root,f.ids.load,&impulse)==e::ECS_OK,"actual queued load");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_compound&&!compounds.adds,"empty root no native shape");
    const auto first=child(f,root,box({.3f,.3f,.3f}),{0,0,0}),second=child(f,root,sphere(.3f),{2,0,0});
    check(p::physics_step(w).status==p::PhysicsStatus::compound_capacity&&!compounds.adds&&
        static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,root,f.ids.load))->impulse.x==2,"per-root capacity preserves actual load");
    check(e::ecs_despawn(f.ecs,second)==e::ECS_OK,"restore per-root limit");
    auto t=pose(f,first);t.scale.x=2;check(e::ecs_set(f.ecs,first,f.scene.local,&t)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_compound,"unscaled child policy");
    t.scale.x=1;t.translation.x=100;check(e::ecs_set(f.ecs,first,f.scene.local,&t)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_compound,"child plus extent outside configured root radius");
    t.translation.x=0;t.rotation={};check(e::ecs_set(f.ecs,first,f.scene.local,&t)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_compound,"invalid child quaternion");
    t.rotation.w=1;check(e::ecs_set(f.ecs,first,f.scene.local,&t)==e::ECS_OK,"restore valid local shape");
    reparent(f,first,{});check(p::physics_step(w).status==p::PhysicsStatus::invalid_compound,"unresolved child relation rejected");
    reparent(f,first,first);check(p::physics_step(w).status==p::PhysicsStatus::invalid_compound,"self parent rejected");
    reparent(f,first,root);
    const auto nested=compound();check(e::ecs_set(f.ecs,first,f.ids.collider,&nested)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_compound,"nested compound explicitly unsupported");
    const p::Collider3D tri{p::Shape3D::triangle_mesh,{},0};
    check(e::ecs_set(f.ecs,first,f.ids.collider,&tri)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::unsupported,"triangle mesh child explicitly unsupported");
    const auto restored=box({.3f,.3f,.3f});check(e::ecs_set(f.ecs,first,f.ids.collider,&restored)==e::ECS_OK,"restore primitive");
    steps(w,1);check(compounds.adds==1&&fabsf(velocity(f,root).linear.x-1)<.01f&&static_cast<const p::Load3D *>(e::ecs_get_const(f.ecs,root,f.ids.load))->impulse.x==0,
        "actual retry consumes impulse once");
    const auto wrong=spawn(f,body(p::Motion3D::static_body),sphere(.3f),{5,0,0});reparent(f,first,wrong);
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_compound&&!observed.removes,"live noncompound parent fails before native changes");
    reparent(f,first,root);steps(w,1);check(compounds.adds==1,"unchanged repaired composition no rebuild");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();const auto one=spawn(f,body(p::Motion3D::static_body),compound(),{0,0,0});
    const auto two=spawn(f,body(p::Motion3D::static_body),compound(),{10,0,0});
    child(f,one,sphere(.3f),{0,0,0});child(f,two,sphere(.3f),{0,0,0});
    cfg=compound_config(2,1,3,2);w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"root budget fixture");
    check(p::physics_step(w).status==p::PhysicsStatus::compound_capacity&&!compounds.adds,"root count capacity before native creation");p::physics_destroy(w);
    cfg.compounds={2,2,2};w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"total child budget fixture");
    steps(w,1);const auto excess=child(f,two,sphere(.3f),{2,0,0});
    check(p::physics_step(w).status==p::PhysicsStatus::compound_capacity&&compounds.adds==2&&!observed.removes&&
        ray(w,{10,3,0},{10,-1,0}).entity==two,"total child capacity preserves already committed roots");
    check(e::ecs_despawn(f.ecs,excess)==e::ECS_OK,"restore total child capacity");steps(w,1);
    check(compounds.adds==2,"no rebuild after rejected composition");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void fault_and_reparent(){
    auto f=fixture();auto cfg=compound_config(2,2,4,3);
    const auto a=spawn(f,body(p::Motion3D::static_body),compound(),{0,0,0}),b=spawn(f,body(p::Motion3D::static_body),compound(),{10,0,0});
    child(f,a,sphere(.3f),{-2,0,0});const auto moving=child(f,a,sphere(.3f),{2,0,0});child(f,b,sphere(.3f),{-2,0,0});
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"two roots for explicit reparent");
    steps(w,1);check(compounds.adds==2&&p::physics_stats(w).compound_children==3,"two actual roots");
    // Sparse tag removal/reinsert changes dense row order without changing
    // the authored composition. Canonical order must not rebuild native bodies.
    check(e::ecs_remove(f.ecs,moving,f.ids.compound_child)==e::ECS_OK&&
        e::ecs_add(f.ecs,moving,f.ids.compound_child,nullptr)==e::ECS_OK,"permute actual tag iteration");
    steps(w,1);check(compounds.adds==2&&!observed.removes,"canonical child order ignores sparse iteration permutation");
    reparent(f,moving,b);steps(w,1);check(compounds.adds==4&&observed.removes==2&&!ray(w,{2,3,0},{2,-1,0}).hit&&ray(w,{12,3,0},{12,-1,0}).entity==b,
        "reparent updates both native roots without duplicate shape");
    p::physics_destroy(w);
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"partial creation fault world");compounds.fail_second=true;
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted,"failure after first actual compound creation");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void shared_budget_and_partial_native_cleanup(){
    auto f=fixture();const auto as=assets();
    const auto h=request_mesh(as,"first.obj",tetra,sizeof(tetra)-1),k=request_mesh(as,"second.obj",wider,sizeof(wider)-1);
    const auto first_src=source("first.obj",h),second_src=source("second.obj",k);
    const auto root=spawn(f,body(p::Motion3D::static_body),compound(),{0,0,0});
    const auto a=hull_child(f,root,first_src,{0,0,0}),b=hull_child(f,root,second_src,{3,0,0});
    auto cfg=mesh_config(as,1,1);cfg.compounds={1,2,2};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"one-solver-slot two-child fixture");
    check(p::physics_step(w).status==p::PhysicsStatus::mesh_capacity&&!compounds.adds,"distinct mesh keys exceed configured shape budget before mutation");
    p::physics_destroy(w);cfg.mesh_colliders.max_shapes=2;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,compound_backend());check(w,"two mesh shapes with one native body");
    steps(w,1);check(p::physics_stats(w).mesh_shapes==2&&compounds.mesh_slots[0]!=compounds.mesh_slots[1]&&
        ray(w,{3.8f,3,.8f},{3.8f,-1,.8f}).entity==root,"two distinct native meshes within shared optional capacity");
    // A non-body, unmarked source by itself is not a silent physical shape.
    e::EcsEntity unused{};check(e::ecs_spawn(f.ecs,{&f.ids.mesh_source,1},&unused)==e::ECS_OK&&
        e::ecs_set(f.ecs,unused,f.ids.mesh_source,&first_src)==e::ECS_OK&&
        !e::ecs_has(f.ecs,unused,f.ids.body),"mesh source alone does not imply a body");
    const p::Collider3D hull{p::Shape3D::convex_mesh,{},0};
    check(e::ecs_set(f.ecs,unused,f.ids.collider,&hull)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&
        compounds.adds==1&&!observed.removes,"unused unmarked shape source fails preflight");
    check(e::ecs_despawn(f.ecs,unused)==e::ECS_OK&&e::ecs_alive(f.ecs,a)&&e::ecs_alive(f.ecs,b),"only unreferenced test source removed");
    steps(w,1);p::physics_destroy(w);
    // Exercise actual native partial acquisition failure, not just a fake
    // callback refusal: first child owns a real shared source, second fails.
    auto native=p::bullet_backend();void *ctx=native.create(cfg);check(ctx,"actual native cleanup context");
    const auto *mesh=static_cast<const a::MeshData *>(a::asset_get(as.server,h,as.type));
    const auto *other=static_cast<const a::MeshData *>(a::asset_get(as.server,k,as.type));check(mesh&&other,"ready CPU source payloads");
    p::BackendCompoundChild3D descriptors[]{
        {hull,{{0,0,0},{0,0,0,1}},0,mesh},
        {hull,{{3,0,0},{0,0,0,1}},2,other}
    };
    const p::BodyState3D state{{{0,0,0},{0,0,0,1}},{}};
    const auto fixed=body(p::Motion3D::static_body);
    check(!native.add_compound(ctx,0,fixed,state,descriptors,2,false),"native second child fails after first actual acquisition");
    // Reuse same body AND mesh slot with different real payload; leaked
    // ownership would leave the original smaller hull alive in slot zero.
    descriptors[0].mesh=other;descriptors[1].mesh_slot=1;
    check(native.add_compound(ctx,0,fixed,state,descriptors,2,false)&&native.step(ctx,.016f),"native body/shared shape slots reusable after partial failure");
    p::BackendHit3D hit{};
    check(native.raycast(ctx,{{.8f,3,.8f},{.8f,-1,.8f},1,1},&hit)&&hit.hit&&hit.slot==0,
        "new larger shared mesh is actual native geometry after failed acquisition");
    native.destroy(ctx);check(a::asset_release(as.server,h)==a::ASSET_OK&&a::asset_release(as.server,k)==a::ASSET_OK,"release explicit caller-owned sources");
    a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}

}
int main(){real_composition_edits();shared_asset_and_joint();dynamic_compound();budgets_and_invalid();fault_and_reparent();shared_budget_and_partial_native_cleanup();puts("Physics actual compound geometry PASS");}
