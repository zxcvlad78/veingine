#include "mesh_test_fixture.hpp"
#include "../src/jolt_internal.hpp"
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>

namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
struct Trace final:JPH::ContactListener{
    bool floor{},wall{},edge{},corner{};
    void track(const JPH::ContactManifold &m){
        const auto n=m.mWorldSpaceNormal;
        floor|=fabsf(n.GetY())>.99f;wall|=fabsf(n.GetX())>.99f;
        edge|=fabsf(n.GetX())>.1f&&fabsf(n.GetY())>.5f;
        corner|=floor&&wall;
    }
    void OnContactAdded(const JPH::Body &,const JPH::Body &,const JPH::ContactManifold &m,JPH::ContactSettings &)override{track(m);}
    void OnContactPersisted(const JPH::Body &,const JPH::Body &,const JPH::ContactManifold &m,JPH::ContactSettings &)override{track(m);}
};
void true_corner_and_edge(){
    auto f=fixture();auto as=assets();
    constexpr char corner[]="v -3 0 -3\nv 1 0 -3\nv 1 0 3\nv -3 0 3\nv 1 2 -3\nv 1 2 3\nf 1 4 2\nf 2 4 3\nf 2 3 5\nf 3 6 5\n";
    auto h=request_mesh(as,"corner.obj",corner,sizeof(corner)-1);
    auto floor=spawn_mesh(f,source("corner.obj",h),{p::Shape3D::triangle_mesh,{},0},{0,0,0});
    auto ground=body(p::Motion3D::static_body);ground.friction=0;
    check(e::ecs_set(f.ecs,floor,f.ids.body,&ground)==e::ECS_OK,"corner material");
    auto dynamic=body(p::Motion3D::dynamic_body);dynamic.friction=0;
    auto ball=spawn(f,dynamic,sphere(.4f),{-1,.4f,0});
    p::Velocity3D moving{{3,0,0},{}};
    check(e::ecs_set(f.ecs,ball,f.ids.velocity,&moving)==e::ECS_OK,"actual initial horizontal motion");
    auto cfg=mesh_config(as,2,1,4);auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual corner mesh world");
    auto &native=*static_cast<p::jolt_detail::Context *>(observed.native);
    Trace trace;native.system.SetContactListener(&trace);
    for(uint32_t tick=0;tick<120;++tick){trace.floor=trace.wall=false;steps(w,1);}const auto at=pose(f,ball).translation;
    check(trace.corner&&fabsf(at.x-.6f)<.03f&&fabsf(at.y-.4f)<.03f&&fabsf(velocity(f,ball).linear.x)<.03f,
        "distinct floor and wall contacts both remain; sphere stops at true corner");
    printf("Sphere corner: native floor + wall contacts, pose x=%.5f y=%.5f\n",double(at.x),double(at.y));
    native.system.SetContactListener(nullptr);p::physics_destroy(w);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);

    f=fixture();as=assets();
    constexpr char edge[]="v -3 0 -3\nv 0 0 -3\nv 0 0 3\nv -3 0 3\nf 1 4 2\nf 2 4 3\n";
    h=request_mesh(as,"edge.obj",edge,sizeof(edge)-1);
    spawn_mesh(f,source("edge.obj",h),{p::Shape3D::triangle_mesh,{},0},{0,0,0});
    ball=spawn(f,dynamic,sphere(.4f),{.15f,.3f,0});
    cfg=mesh_config(as,2,1,2);cfg.gravity={};w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual exposed edge world");
    auto &edge_native=*static_cast<p::jolt_detail::Context *>(observed.native);
    Trace exposed;edge_native.system.SetContactListener(&exposed);
    steps(w,3);const auto displaced=pose(f,ball).translation;
    check(exposed.edge&&displaced.x>.15f&&displaced.y>.3f,"no face witness beyond actual edge: native inclined edge contact retained");
    printf("Exposed edge: actual inclined contact moves sphere x=%.5f y=%.5f\n",double(displaced.x),double(displaced.y));
    edge_native.system.SetContactListener(nullptr);p::physics_destroy(w);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
struct NativeHits final:JPH::CollideShapeCollector{
    JPH::CollideShapeResult results[64];
    uint32_t count{};
    void AddHit(const JPH::CollideShapeResult &hit)override{check(count<64,"bounded real native diagnostic hits");results[count++]=hit;}
};
void compare_native_candidates(uint32_t minimum,const char *label){
    auto &native=*static_cast<p::jolt_detail::Context *>(observed.native);
    const auto static_slot=observed.body_slots[0],dynamic_slot=1-static_slot;
    const JPH::BodyID ids[]{native.slots[dynamic_slot],native.slots[static_slot]};
    {
        JPH::BodyLockMultiRead lock(native.system.GetBodyLockInterface(),ids,2);
        const auto *ball=lock.GetBody(0),*mesh=lock.GetBody(1);
        check(ball&&mesh&&ball->IsDynamic()&&mesh->IsStatic(),"actual native body pair");
        const auto t1=JPH::Mat44::sRotation(ball->GetRotation());
        const auto t2=mesh->GetCenterOfMassTransform().PostTranslated(-ball->GetCenterOfMassPosition()).ToMat44();
        JPH::CollideShapeSettings settings;settings.mCollectFacesMode=JPH::ECollectFacesMode::CollectFaces;settings.mMaxSeparationDistance=.02f;
        NativeHits original,candidate;const JPH::ShapeFilter filter;
        JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(*ball,*mesh,t1,t2,settings,original,filter);
        p::jolt_detail::collide_mesh(*ball,*mesh,t1,t2,settings,candidate,filter);
        check(original.count>=minimum&&original.count==candidate.count,label);
        for(uint32_t i=0;i<original.count;++i){
            const auto &a=original.results[i],&b=candidate.results[i];
            check(a.mContactPointOn1==b.mContactPointOn1&&a.mContactPointOn2==b.mContactPointOn2&&a.mPenetrationAxis==b.mPenetrationAxis&&
                a.mPenetrationDepth==b.mPenetrationDepth&&a.mSubShapeID1==b.mSubShapeID1&&a.mSubShapeID2==b.mSubShapeID2&&a.mBodyID2==b.mBodyID2&&
                a.mShape1Face.size()==b.mShape1Face.size()&&a.mShape2Face.size()==b.mShape2Face.size(),
                "native preserved contact order and fields unchanged");
            for(uint32_t j=0;j<a.mShape1Face.size();++j)check(a.mShape1Face[j]==b.mShape1Face[j],"native preserved face1 unchanged");
            for(uint32_t j=0;j<a.mShape2Face.size();++j)check(a.mShape2Face[j]==b.mShape2Face[j],"native preserved face2 unchanged");
        }
        printf("%s: %u genuine SDK contacts unchanged\n",label,original.count);
    }
}
void dense_fallback(){
    auto f=fixture();auto as=assets();
    constexpr uint32_t side=5,count=side*side,index_count=(side-1)*(side-1)*6;
    a::MeshVertex vertices[count]{};uint32_t indices[index_count]{};uint32_t next=0;
    for(uint32_t z=0;z<side;++z)for(uint32_t x=0;x<side;++x)vertices[z*side+x]={{(float(x)-2)*.001f,0,(float(z)-2)*.001f},{1,1,1},{0,1,0}};
    for(uint32_t z=0;z+1<side;++z)for(uint32_t x=0;x+1<side;++x){
        const uint32_t i=z*side+x,j=i+side;indices[next++]=i;indices[next++]=j;indices[next++]=i+1;
        indices[next++]=i+1;indices[next++]=j;indices[next++]=j+1;
    }
    uint8_t bytes[16+sizeof(vertices)+sizeof(indices)]{};
    check(a::mesh_asset_encode(bytes,sizeof(bytes),vertices,count,1,indices,index_count,false),"actual densely tessellated asset");
    const auto h=request_mesh(as,"dense.mesh",bytes,sizeof(bytes));
    spawn_mesh(f,source("dense.mesh",h),{p::Shape3D::triangle_mesh,{},0},{});
    spawn(f,body(p::Motion3D::dynamic_body),sphere(.4f),{0,.405f,0});
    auto cfg=mesh_config(as,2,1,index_count/3);cfg.gravity={};cfg.limits.min_extent=.0001f;
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"dense native fixture");
    steps(w,1);compare_native_candidates(9,"Dense overflow");
    p::physics_destroy(w);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}
void shallow_distinct_planes(){
    auto f=fixture();const auto as=assets();
    // Two shallow but genuinely different planes in one mesh; native
    // enhanced edge processing accepts both actual supporting faces.
    constexpr char shallow[]="v -2 0 -2\nv 0 0 -2\nv 0 0 2\nv -2 0 2\nv 2 .02 -2\nv 2 .02 2\nf 1 4 2\nf 2 4 3\nf 2 3 5\nf 5 3 6\n";
    const auto h=request_mesh(as,"shallow.obj",shallow,sizeof(shallow)-1);
    spawn_mesh(f,source("shallow.obj",h),{p::Shape3D::triangle_mesh,{},0},{});
    spawn(f,body(p::Motion3D::dynamic_body),sphere(.4f),{-.001f,.405f,0});
    auto cfg=mesh_config(as,2,1,4);cfg.gravity={};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,backend());check(w,"actual shallow crease fixture");
    steps(w,1);compare_native_candidates(2,"Distinct shallow planes");
    p::physics_destroy(w);a::asset_server_destroy(as.server);e::ecs_destroy(f.ecs);
}

}
int main(){true_corner_and_edge();dense_fallback();shallow_distinct_planes();puts("Jolt sphere-mesh real contact preservation PASS");}
