#include "mesh_test_fixture.hpp"
#if defined(VEINGINE_TEST_JOLT_HULL)
#include "../src/jolt_internal.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#endif
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
constexpr bool front_faces=
#if defined(VEINGINE_TEST_JOLT_HULL)
    true;
#else
    false;
#endif
void triangle_policy(p::PhysicsConfig &cfg){
    if(!front_faces){cfg.mesh_colliders.triangle_edge_distance=.05f;cfg.mesh_colliders.triangle_weld_distance=.0001f;}
}
p::Collider3D triangle(float margin=0){return {p::Shape3D::triangle_mesh,{},margin};}
e::EcsEntity spawn_triangle(Fixture &f,const p::MeshColliderSource3D &src,s::Vec3 at,float margin=0){
    return spawn_mesh(f,src,triangle(margin),at);
}
// One connected, planar U-shaped surface with an open centre. Explicit
// topology, not a bounding box, and no phantom triangles across the gap.
constexpr uint32_t u_indices[]{0,5,1,0,4,5,2,7,3,2,6,7,
    4,9,5,4,8,9,5,10,6,5,9,10,6,11,7,6,10,11};
constexpr uint32_t u_count=12;
constexpr uint32_t u_index_count=sizeof(u_indices)/sizeof(*u_indices);
constexpr size_t u_bytes=16+u_count*sizeof(a::MeshVertex)+u_index_count*sizeof(uint32_t);
void u_mesh(uint8_t (&bytes)[u_bytes],float height){
    const float xs[]{-3,-1,1,3},zs[]{-3,1,3};
    a::MeshVertex vertices[u_count]{};
    for(uint32_t z=0;z<3;++z)for(uint32_t x=0;x<4;++x){
        auto &v=vertices[z*4+x];v={{xs[x],height,zs[z]},{1,1,1},{0,1,0}};
    }
    check(a::mesh_asset_encode(bytes,sizeof(bytes),vertices,u_count,1,u_indices,u_index_count,false),"actual indexed U source");
}
struct Contacts {e::EcsEntity floor,ball,gap;uint32_t ball_points{},gap_points{};};
bool contact(void *ctx,const p::PhysicsContact3D &row){
    auto &c=*static_cast<Contacts *>(ctx);
    if((row.a==c.floor&&row.b==c.ball)||(row.b==c.floor&&row.a==c.ball)){
        check(fabsf(row.normal_on_b.y)>.9f&&row.separation<=0,"actual triangle contact normal and separation");++c.ball_points;
    }
    if((row.a==c.floor&&row.b==c.gap)||(row.b==c.floor&&row.a==c.gap))++c.gap_points;
    return true;
}
void u_surface_and_reload(){
    auto f=fixture();const auto as=assets();uint8_t bytes[u_bytes]{};u_mesh(bytes,0);
    const auto h=request_mesh(as,"u.mesh",bytes,sizeof(bytes),7);const auto src=source("u.mesh",h,7);
    const auto first=spawn_triangle(f,src,{0,0,0},front_faces?0:.02f),second=spawn_triangle(f,src,{10,0,0},front_faces?0:.02f);
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-2,3,-1});
    const auto gap=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{-.55f,3,-1});
    auto cfg=mesh_config(as,4,1,10);if(!front_faces)cfg.max_contact_pairs=4;triangle_policy(cfg);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual U triangle world");
    steps(w,1);const auto st=p::physics_stats(w);
    check(st.mesh_shapes==1&&st.triangle_shapes==1&&!st.convex_shapes&&st.mesh_shape_capacity==1&&observed.adds==2&&observed.slots[0]==observed.slots[1],"shared actual BVH slot");
#if defined(VEINGINE_TEST_JOLT_HULL)
    auto &native=*static_cast<p::jolt_detail::Context *>(observed.native);
    {
        JPH::BodyLockRead a(native.system.GetBodyLockInterface(),native.slots[observed.body_slots[0]]);
        check(a.SucceededAndIsInBroadPhase(),"first native triangle body");
        const auto *shape=a.GetBody().GetShape();a.ReleaseLock();
        JPH::BodyLockRead b(native.system.GetBodyLockInterface(),native.slots[observed.body_slots[1]]);
        check(b.SucceededAndIsInBroadPhase()&&shape==b.GetBody().GetShape()&&shape->GetSubType()==JPH::EShapeSubType::Mesh&&
              shape->GetStats().mNumTriangles==10&&observed.prepares==1,"actual 10-triangle native BVH pointer shared");
    }
#endif
    // Rays are placed away from the dynamic spheres.
    check(ray(w,{-2,3,0},{-2,-1,0}).entity==first&&ray(w,{2,3,0},{2,-1,0}).entity==first&&
        ray(w,{0,3,2},{0,-1,2}).entity==first,"actual surface arms and connecting strip");
    check(!ray(w,{0,3,0},{0,-1,0}).hit,"ray in U opening inside AABB passes through");
    check(ray(w,{8,3,0},{8,-1,0}).entity==second&&!ray(w,{10,3,0},{10,-1,0}).hit,"same shared geometry translated");
    steps(w,179);const float settled=pose(f,ball).translation.y;
    check(fabsf(settled-.3f)<.02f&&fabsf(velocity(f,ball).linear.y)<.03f&&pose(f,gap).translation.y<-10,"sphere rests on real surface; sphere in U gap falls through");
    if(!front_faces){Contacts contacts{first,ball,gap};check(p::physics_visit_contacts(w,contact,&contacts).status==p::PhysicsStatus::ok&&contacts.ball_points>0&&!contacts.gap_points,
        "real manifold only on actual triangles");}
    check(e::ecs_despawn(f.ecs,gap)==e::ECS_OK&&e::ecs_despawn(f.ecs,second)==e::ECS_OK,"remove gap body and other sharing static body");
    steps(w,240);check(p::physics_stats(w).triangle_shapes==1&&ray(w,{-2,3,0},{-2,-1,0}).entity==first,"last shared body retains BVH");
#if defined(VEINGINE_TEST_JOLT_HULL)
    uint32_t sleeping=0;
    for(uint32_t slot=0;slot<native.capacity;++slot)if(p::jolt_detail::valid_slot(native,slot)){
        JPH::BodyLockRead lock(native.system.GetBodyLockInterface(),native.slots[slot]);
        if(lock.SucceededAndIsInBroadPhase()&&lock.GetBody().IsDynamic()&&!lock.GetBody().IsActive())++sleeping;
    }
    check(sleeping==1,"actual native dynamic body sleeping before support removal");
    auto lifted=pose(f,ball);lifted.translation.y=3;
    check(e::ecs_set(f.ecs,ball,f.scene.local,&lifted)==e::ECS_OK,"teleport sleeping body with zero velocity");
    steps(w,1);check(velocity(f,ball).linear.y<-.1f,"zero-velocity teleport wakes edited dynamic body");
    steps(w,240);check(fabsf(pose(f,ball).translation.y-.3f)<.02f,"actual body settles again before support reload");
#endif
    // Real published revision replaces the last shape, even if the original
    // asset allocation is freed by AssetServer. Sphere has been sleeping on
    // that exact static support: loss of support must wake it.
    u_mesh(bytes,-2);check(a::asset_reload_memory(as.server,h,bytes,sizeof(bytes))==a::ASSET_OK,"pending reload lower platform");steps(w,1);
    check(observed.adds==2&&fabsf(ray(w,{-2,3,0},{-2,-1,0}).position.y)<.001f,"in-flight reload preserves old BVH");
    pump(as);steps(w,1);
    const float released=velocity(f,ball).linear.y;
    check(observed.adds==3&&ray(w,{-2,3,0},{-2,-3,0}).entity==first&&fabsf(ray(w,{-2,3,0},{-2,-3,0}).position.y+2)<.001f,
        "actual new triangle geometry replaced and query height changed");
    check(released<-.1f,"sleeping dynamic body wakes on removed triangle support");
    steps(w,180);check(fabsf(pose(f,ball).translation.y+1.7f)<.02f,"actual body settles on reloaded lower surface");
    check(a::asset_reload_memory(as.server,h,"broken",6)==a::ASSET_OK,"failed reload");pump(as);steps(w,1);
    check(observed.adds==3,"failed asset reload keeps exact geometry revision");
    check(a::asset_release(as.server,h)==a::ASSET_OK,"caller drops last source reference");
    const auto invalid=p::physics_step(w);check(invalid.status==p::PhysicsStatus::invalid_mesh&&invalid.entity==first&&!p::physics_stats(w).faulted&&
        fabsf(ray(w,{-2,3,0},{-2,-3,0}).position.y+2)<.001f,"stale source rejected; native BVH owns its arrays");
    const auto next=request_mesh(as,"u.mesh",bytes,sizeof(bytes),7);
    check(next.slot==h.slot&&next.generation!=h.generation&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh,"reused source slot needs explicit rebind");
    const auto rebound=source("u.mesh",next,7);check(e::ecs_set(f.ecs,first,f.ids.mesh_source,&rebound)==e::ECS_OK,"exact rebind");steps(w,1);
    check(observed.adds==4,"rebound BVH rebuilt");
    check(e::ecs_despawn(f.ecs,first)==e::ECS_OK,"remove last static shape");steps(w,1);
    check(!p::physics_stats(w).triangle_shapes&&velocity(f,ball).linear.y<-.1f,"last shape removed and support released");
    printf("Triangle actual U gap, indexed support y=%.5f, reload wake vy=%.5f; revision/generation and shared lifetime passed\n",settled,released);
    p::physics_destroy(w);check(a::asset_release(as.server,next)==a::ASSET_OK&&!a::asset_stats(as.server).payload_bytes,"source allocations released");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
constexpr char tetra[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
void mixed_shape_and_joint(){
    auto f=fixture();const auto as=assets();const auto h=request_mesh(as,"tetra.obj",tetra,sizeof(tetra)-1);const auto src=source("tetra.obj",h);
    const auto first=spawn_triangle(f,src,{0,4,0});
    const auto second=spawn_mesh(f,src,{p::Shape3D::convex_mesh,{},0},{5,4,0});
    const auto ball=spawn(f,body(p::Motion3D::dynamic_body),sphere(.3f),{2,4,0});
    p::Constraint3D params{};params.kind=p::ConstraintKind3D::fixed;params.anchor_a={2,0,0};
    const p::ConstraintBodies3D endpoints{first,ball};e::EcsEntity joint{};
    check(e::ecs_spawn(f.ecs,{&f.ids.constraint,1},&joint)==e::ECS_OK&&e::ecs_set(f.ecs,joint,f.ids.constraint,&params)==e::ECS_OK&&
          e::ecs_set(f.ecs,joint,f.ids.constraint_bodies,&endpoints)==e::ECS_OK,"actual triangle endpoint joint");
    auto cfg=mesh_config(as,3,2,4);triangle_policy(cfg);cfg.max_constraints=1;cfg.max_constraint_anchor=4;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"mixed convex and triangle world");observed.require_joint_retired=true;
    steps(w,120);auto st=p::physics_stats(w);
    check(st.mesh_shapes==2&&st.convex_shapes==1&&st.triangle_shapes==1&&observed.slots[0]!=observed.slots[1]&&
        observed.joints_added==1&&fabsf(pose(f,ball).translation.y-4)<.02f,"same asset revision + margin but different kind requires different real native shapes");
    check(ray(w,{.2f,7,.2f},{.2f,3,.2f}).entity==first,"OBJ nonindexed real triangle ray");
    // Change the triangle's shape kind, keeping its exact source and margin.
    const p::Collider3D convex{p::Shape3D::convex_mesh,{},0};
    check(e::ecs_set(f.ecs,first,f.ids.collider,&convex)==e::ECS_OK,"switch actual source shape kind");steps(w,120);st=p::physics_stats(w);
    check(st.mesh_shapes==1&&st.convex_shapes==1&&!st.triangle_shapes&&observed.adds==3&&observed.removes==1&&
        observed.slots[2]==observed.slots[1]&&observed.joints_removed==1&&observed.joints_added==2&&fabsf(pose(f,ball).translation.y-4)<.02f,
        "kind switch merges actual convex shape; joint retired before replacement and restored");
    const auto concave=triangle();check(e::ecs_set(f.ecs,first,f.ids.collider,&concave)==e::ECS_OK,"restore triangle kind");steps(w,1);
    check(p::physics_stats(w).triangle_shapes==1&&observed.joints_removed==2&&observed.joints_added==3,"recreate triangle and joint");
    // Reload actual source revision: both native shapes change, but fixture
    // checks the native joint disappears before body recreation.
    check(a::asset_reload_memory(as.server,h,tetra,sizeof(tetra)-1)==a::ASSET_OK,"actual source revision reload");pump(as);steps(w,120);
    check(observed.adds==6&&observed.joints_removed==3&&observed.joints_added==4&&fabsf(pose(f,ball).translation.y-4)<.02f,
        "shape kinds share source but not native topology; joint survives new exact revision");
    check(e::ecs_despawn(f.ecs,first)==e::ECS_OK,"retire triangle endpoint");steps(w,1);
    check(observed.joints_removed==4&&velocity(f,ball).linear.y<-.1f&&p::physics_stats(w).mesh_shapes==1&&ray(w,{5.2f,7,.2f},{5.2f,3,.2f}).entity==second,
        "constraint removal wakes actual dynamic body; other kind still present");
    p::physics_destroy(w);check(a::asset_release(as.server,h)==a::ASSET_OK,"release source");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
struct SlopeContact {e::EcsEntity floor,ball;uint32_t count{};};
bool slope_contact(void *opaque,const p::PhysicsContact3D &row){
    auto &c=*static_cast<SlopeContact *>(opaque);
    if((row.a==c.floor&&row.b==c.ball)||(row.b==c.floor&&row.a==c.ball)){
        check(fabsf(fabsf(row.normal_on_b.x)-.4472136f)<.03f&&fabsf(fabsf(row.normal_on_b.y)-.8944272f)<.03f,
              "edge policy preserves real inclined face normal");++c.count;
    }
    return true;
}
void inclined_support(){
    auto f=fixture();const auto as=assets();
    constexpr char ramp[]="v -5 -2.5 -5\nv 5 2.5 -5\nv 5 2.5 5\nv -5 -2.5 5\nf 1 4 2\nf 2 4 3\n";
    const auto h=request_mesh(as,"ramp.obj",ramp,sizeof(ramp)-1);
    const auto floor=spawn_triangle(f,source("ramp.obj",h),{0,0,0});
    auto sliding=body(p::Motion3D::dynamic_body);sliding.friction=0;
    const auto ball=spawn(f,sliding,sphere(.3f),{0,2,0});
    auto cfg=mesh_config(as,2,1,2);triangle_policy(cfg);
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,real_mesh_backend());check(w,"inclined triangle world");
    steps(w,75);const auto pos=pose(f,ball).translation;
    check(pos.x<-.2f&&velocity(f,ball).linear.x<-.2f,"sphere actually slides downhill; no fake horizontal floor normal");
    if(!front_faces){SlopeContact c{floor,ball};check(p::physics_visit_contacts(w,slope_contact,&c).status==p::PhysicsStatus::ok&&c.count,"actual inclined contact");}
    else {auto hit=ray(w,{1,4,0},{1,-4,0});check(hit.entity==floor&&fabsf(hit.position.y-.5f)<.001f&&fabsf(hit.normal.x+.4472136f)<.03f,"actual inclined native mesh ray");}
    p::physics_destroy(w);check(a::asset_release(as.server,h)==a::ASSET_OK,"release inclined resource");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void malformed_and_budgets(){
    auto f=fixture();const auto as=assets();uint8_t bytes[u_bytes]{};u_mesh(bytes,0);
    const auto h=request_mesh(as,"u.mesh",bytes,sizeof(bytes));auto src=source("u.mesh",h);
    const auto ent=spawn_triangle(f,src,{0,0,0});auto cfg=mesh_config(as,2,1,10);
    auto no_triangle=backend();no_triangle.capabilities&=~(p::physics_triangle_mesh_any|p::physics_triangle_edges);
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,no_triangle),"configured triangle requires capability");
    auto too_large=cfg;too_large.mesh_colliders.max_triangles=uint32_t(1)<<22;
    if(!front_faces)check(!p::physics_create(f.ecs,f.scene,f.ids,too_large,real_mesh_backend()),"compressed BVH leaf representability limit");
    auto no_edges=backend();no_edges.capabilities&=~p::physics_triangle_edges;
    auto edge_cfg=cfg;edge_cfg.mesh_colliders.triangle_edge_distance=.05f;edge_cfg.mesh_colliders.triangle_weld_distance=.0001f;
    check(!p::physics_create(f.ecs,f.scene,f.ids,edge_cfg,no_edges),"configured internal-edge policy requires explicit backend capability");
    auto malformed=cfg;malformed.mesh_colliders.triangle_edge_distance=.05f;
    check(!p::physics_create(f.ecs,f.scene,f.ids,malformed,real_mesh_backend()),"edge policy requires both authored distances");
    malformed.mesh_colliders.triangle_weld_distance=.1f;
    check(!p::physics_create(f.ecs,f.scene,f.ids,malformed,real_mesh_backend()),"weld distance cannot exceed minimum authored extent");
    auto disabled=cfg;disabled.mesh_colliders.max_triangles=0;disabled.mesh_colliders.triangle_surface=p::TriangleSurface3D::two_sided;auto *w=p::physics_create(f.ecs,f.scene,f.ids,disabled,backend());check(w,"triangle disabled world");
    check(p::physics_step(w).status==p::PhysicsStatus::unsupported&&!observed.adds,"zero triangle budget refuses triangle before creation");p::physics_destroy(w);
    // Geometry capacity precedes backend mutation.
    auto small=cfg;small.mesh_colliders.max_triangles=9;w=p::physics_create(f.ecs,f.scene,f.ids,small,backend());check(w,"small triangle budget");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"actual index-derived triangle budget");p::physics_destroy(w);
    small=cfg;small.mesh_colliders.max_vertices=11;w=p::physics_create(f.ecs,f.scene,f.ids,small,backend());check(w,"small vertex budget");
    check(p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"actual vertex budget");p::physics_destroy(w);
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"validation world");
    auto dynamic=body(p::Motion3D::dynamic_body);
    check(e::ecs_set(f.ecs,ent,f.ids.body,&dynamic)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_body&&!observed.adds,"dynamic triangle prohibited");
    auto kinematic=body(p::Motion3D::kinematic_body);
    check(e::ecs_set(f.ecs,ent,f.ids.body,&kinematic)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_body&&!observed.adds,"kinematic triangle prohibited");
    auto fixed=body(p::Motion3D::static_body);check(e::ecs_set(f.ecs,ent,f.ids.body,&fixed)==e::ECS_OK,"restore static body");
    const a::MeshVertex verts[]{{{0,0,0},{1,1,1},{0,1,0}},{{1,0,0},{1,1,1},{0,1,0}},{{0,0,1},{1,1,1},{0,1,0}},{{1,0,1},{1,1,1},{0,1,0}}};
    const uint32_t bad_indices[]{0,1,1};uint8_t bad[16+sizeof(verts)+sizeof(bad_indices)]{};
    check(a::mesh_asset_encode(bad,sizeof(bad),verts,4,1,bad_indices,3,false),"render-valid but repeated triangle index");
    auto degenerate=request_mesh(as,"degenerate.mesh",bad,sizeof(bad));auto invalid=source("degenerate.mesh",degenerate);
    check(e::ecs_set(f.ecs,ent,f.ids.mesh_source,&invalid)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"degenerate triangle rejected before native changes");
    uint8_t incomplete[16+sizeof(verts)]{};check(a::mesh_asset_encode(incomplete,sizeof(incomplete),verts,4,1,nullptr,0,false),"render-valid non-triplet data");
    auto inc=request_mesh(as,"incomplete.mesh",incomplete,sizeof(incomplete));invalid=source("incomplete.mesh",inc);
    check(e::ecs_set(f.ecs,ent,f.ids.mesh_source,&invalid)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::invalid_mesh&&!observed.adds,"nonindexed count must be complete triangles");
    check(e::ecs_set(f.ecs,ent,f.ids.mesh_source,&src)==e::ECS_OK,"restore actual valid source");steps(w,1);
    const auto second=spawn_triangle(f,src,{10,0,0});check(second.generation,"second actual body");
    p::physics_destroy(w);w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"native fault world");observed.fail_second=true;
    check(p::physics_step(w).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted,"failure after first native BVH body leaves context destroyable");
    p::physics_destroy(w);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void front_face_queries(){
    if(!front_faces)return;
    auto f=fixture();const auto as=assets();uint8_t bytes[u_bytes]{};u_mesh(bytes,0);
    const auto h=request_mesh(as,"front.mesh",bytes,sizeof(bytes));const auto src=source("front.mesh",h);
    const auto floor=spawn_triangle(f,src,{0,0,0});
    auto cfg=mesh_config(as,3,1,10);cfg.max_query_hits=3;cfg.max_overlap_pairs=3;cfg.gravity={};
    auto legacy=cfg;legacy.mesh_colliders.triangle_surface=p::TriangleSurface3D::two_sided;
    check(!p::physics_create(f.ecs,f.scene,f.ids,legacy,real_mesh_backend()),"legacy two-sided policy must not silently change");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"explicit front-face native terrain");
    auto margin=triangle(.01f);
    check(e::ecs_set(f.ecs,floor,f.ids.collider,&margin)==e::ECS_OK&&p::physics_step(w).status==p::PhysicsStatus::unsupported&&!observed.prepares&&!observed.adds,
        "positive outward triangle margin fails before native preparation");
    margin=triangle();check(e::ecs_set(f.ecs,floor,f.ids.collider,&margin)==e::ECS_OK,"restore zero margin");
    steps(w,1);
    check(ray(w,{-2,2,0},{-2,-2,0}).entity==floor&&!ray(w,{-2,-2,0},{-2,2,0}).hit,"front-only ray respects authored CCW winding");
    const p::Collider3D probes[]{sphere(.2f),box({.2f,.2f,.2f}),{p::Shape3D::capsule_y,{.1f,.1f,0},0}};
    for(const auto &shape:probes){
        p::PhysicsHit3D hit{};
        p::Sweep3D cast{shape,{-2,2,0},{-2,-2,0},{0,0,0,1},1,1};
        check(p::physics_sweep(w,cast,&hit).status==p::PhysicsStatus::ok&&hit.hit&&hit.entity==floor&&fabsf(hit.fraction-.45f)<.002f,"real front face primitive cast");
        const auto from=cast.from;cast.from=cast.to;cast.to=from;
        check(p::physics_sweep(w,cast,&hit).status==p::PhysicsStatus::ok&&!hit.hit,"back face primitive cast misses");
        cast.from={0,2,0};cast.to={0,-2,0};
        check(p::physics_sweep(w,cast,&hit).status==p::PhysicsStatus::ok&&!hit.hit,"convex cast through open concave gap");
        p::OverlapQuery3D query{shape,{{-2,.1f,0},{0,0,0,1}},1,1};
        p::PhysicsVolumeHit3D rows[3]{};uint32_t count=0;
        check(p::physics_query_overlap(w,query,rows,3,&count).status==p::PhysicsStatus::ok&&count==1&&rows[0].entity==floor,"actual front face primitive volume");
        query.pose.translation.y=-.1f;
        check(p::physics_query_overlap(w,query,rows,3,&count).status==p::PhysicsStatus::ok&&!count,"back face primitive volume excluded");
    }
    check(e::ecs_add(f.ecs,floor,f.ids.sensor,nullptr)==e::ECS_OK,"static mesh sensor tag");
    const auto mover=spawn(f,body(p::Motion3D::dynamic_body),sphere(.2f),{-2,.1f,0});
    steps(w,1);
    check(p::physics_stats(w).overlap_pairs==1&&fabsf(pose(f,mover).translation.y-.1f)<.0001f,"actual triangle sensor overlap without impulse");
    auto t=pose(f,mover);t.translation.y=-.1f;
    check(e::ecs_set(f.ecs,mover,f.scene.local,&t)==e::ECS_OK,"move to back face");steps(w,1);
    check(!p::physics_stats(w).overlap_pairs,"actual mesh sensor back face excluded");
    printf("Jolt front-face ray, sweep, volume and static sensor verified; positive margin rejected\n");
    p::physics_destroy(w);check(a::asset_release(as.server,h)==a::ASSET_OK,"release front mesh");a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void quantization_preflight(){
    if(!front_faces)return;
    auto f=fixture();const auto as=assets();uint8_t bytes[u_bytes]{};u_mesh(bytes,0);
    const auto h=request_mesh(as,"good.mesh",bytes,sizeof(bytes));const auto first=spawn_triangle(f,source("good.mesh",h),{0,0,0});
    // Geometrically nondegenerate source; the thin edge collapses at the
    // SDK's 21-bit native quantization over the 198m authored span.
    const a::MeshVertex v[]{{{-99,0,0},{1,1,1},{0,1,0}},{{-98.99999f,0,0},{1,1,1},{0,1,0}},{{-99,0,1},{1,1,1},{0,1,0}},
                            {{99,0,0},{1,1,1},{0,1,0}},{{98,0,0},{1,1,1},{0,1,0}},{{99,0,1},{1,1,1},{0,1,0}}};
    uint8_t bad[16+sizeof(v)]{};
    check(a::mesh_asset_encode(bad,sizeof(bad),v,6,1,nullptr,0,false),"render-valid quantization-collapse input");
    const auto broken=request_mesh(as,"thin.mesh",bad,sizeof(bad));
    auto cfg=mesh_config(as,2,2,10);cfg.limits.min_extent=.000001f;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"bounded mesh quantization world");
    steps(w,1);u_mesh(bytes,-1);
    check(a::asset_reload_memory(as.server,h,bytes,sizeof(bytes))==a::ASSET_OK,"stage changed first mesh");pump(as);
    const auto second=spawn_triangle(f,source("thin.mesh",broken),{0,0,0});
    const auto r=p::physics_step(w);
    check(r.status==p::PhysicsStatus::invalid_mesh&&r.entity==second&&observed.prepares==3&&observed.adds==1&&observed.removes==0&&
        !p::physics_stats(w).faulted&&fabsf(ray(w,{-2,2,0},{-2,-2,0}).position.y)<.001f,
        "native quantization refusal discards entire staged batch, keeps old shape");
    check(e::ecs_despawn(f.ecs,second)==e::ECS_OK,"remove unsupported native geometry");steps(w,1);
    check(observed.adds==2&&fabsf(ray(w,{-2,2,0},{-2,-2,0}).position.y+1)<.001f&&ray(w,{-2,2,0},{-2,-2,0}).entity==first,"repaired retry creates actual new surface");
    printf("Jolt 21-bit collapse rejected before retirement; old live geometry retained and repaired\n");
    p::physics_destroy(w);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}

}
int main(){u_surface_and_reload();mixed_shape_and_joint();inclined_support();malformed_and_budgets();front_face_queries();quantization_preflight();puts("Physics asset triangle mesh PASS");}
