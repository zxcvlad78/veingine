#include "test_fixture.hpp"
#include "../src/bullet_internal.hpp"
#include "veingine/assets/mesh.hpp"

namespace p=veingine::physics;
namespace d=veingine::physics::bullet_detail;
namespace a=veingine::assets;
using namespace veingine::physics::test;
namespace {
uint32_t random_next(uint32_t &state){state^=state<<13;state^=state>>17;state^=state<<5;return state;}
float uniform(uint32_t &state,float lo,float hi){return lo+(hi-lo)*float(random_next(state)>>8)*(1.f/16777216.f);}
s::Quaternion rotation(uint32_t &seed){
    btQuaternion q;const btVector3 axis(uniform(seed,.1f,1),uniform(seed,.1f,1),uniform(seed,.1f,1));q.setRotation(axis,uniform(seed,-3,3));
    return {float(q.x()),float(q.y()),float(q.z()),float(q.w())};
}
struct NativeContact : btCollisionWorld::ContactResultCallback {
    bool hit{};
    btScalar addSingleResult(btManifoldPoint &point,const btCollisionObjectWrapper *,int,int,const btCollisionObjectWrapper *,int,int) override{
        check(isfinite(float(point.getDistance())),"finite actual native signed distance");
        hit|=point.getDistance()<=0;return 0;
    }
};
// Deliberately exhaustive real Bullet oracle: no DBVT, candidate AABB,
// shared query helper, slot stage, or root order. Every filtered native pair
// is independently evaluated by Bullet's narrow phase.
void exhaustive_shape(const d::BulletWorld &w,const p::OverlapQuery3D &q,uint32_t ignore,bool *out,btConvexShape &shape){
    btCollisionObject source;source.setCollisionShape(&shape);
    source.setWorldTransform(btTransform(btQuaternion(q.pose.rotation.x,q.pose.rotation.y,q.pose.rotation.z,q.pose.rotation.w),
        btVector3(q.pose.translation.x,q.pose.translation.y,q.pose.translation.z)));
    for(int i=0;i<w.world->getNumCollisionObjects();++i){
        auto *target=w.world->getCollisionObjectArray()[i];
        const int index=target->getUserIndex();check(index>=0&&uint32_t(index)<w.capacity,"actual native slot");
        const auto *proxy=target->getBroadphaseHandle();
        if(uint32_t(index)==ignore||!p::sensor_ray_matches(q.sensors,!target->hasContactResponse())||
           !(uint32_t(proxy->m_collisionFilterGroup)&q.mask)||!(uint32_t(proxy->m_collisionFilterMask)&q.group))continue;
        NativeContact cb;w.world->contactPairTest(&source,target,cb);out[index]=cb.hit;
    }
}
void exhaustive(const d::BulletWorld &w,const p::OverlapQuery3D &q,uint32_t ignore,bool *out){
    const auto &c=q.shape;
    switch(c.shape){
    case p::Shape3D::box:{btBoxShape shape({c.dimensions.x,c.dimensions.y,c.dimensions.z});shape.setMargin(c.convex_margin);exhaustive_shape(w,q,ignore,out,shape);return;}
    case p::Shape3D::sphere:{btSphereShape shape(c.dimensions.x);exhaustive_shape(w,q,ignore,out,shape);return;}
    case p::Shape3D::capsule_y:{btCapsuleShape shape(c.dimensions.x,2*c.dimensions.y);exhaustive_shape(w,q,ignore,out,shape);return;}
    default:check(false,"actual primitive oracle source");
    }
}
struct Seen {bool *hits;uint32_t capacity,count{};bool valid{true};};
bool collect(void *opaque,uint32_t slot){
    auto &s=*static_cast<Seen *>(opaque);
    if(slot>=s.capacity||s.hits[slot]){s.valid=false;return false;}
    s.hits[slot]=true;++s.count;return true;
}
bool stop_after_one(void *opaque,uint32_t){++*static_cast<uint32_t *>(opaque);return false;}
void matches_exhaustive(){
    constexpr uint32_t count=100;
    auto cfg=config(count);cfg.gravity={};cfg.max_query_hits=count;
    cfg.compounds={2,4,2};cfg.mesh_colliders.max_shapes=2;cfg.mesh_colliders.max_vertices=4;cfg.mesh_colliders.max_triangles=4;
    const auto backend=p::bullet_backend();void *opaque=backend.create(cfg);check(opaque,"native oracle world");
    auto &w=*static_cast<d::BulletWorld *>(opaque);
    uint32_t seed=0x9b2d8e17u;
    for(uint32_t i=0;i<count-4;++i){
        const auto motion=i%7==0?p::Motion::dynamic_body:i%9==0?p::Motion::kinematic_body:p::Motion::static_body;
        const auto b=body(motion,1u<<(i%3),i%4?7u:3u);
        p::BodyState3D state{{{float(i%5)*3-6,float((i/5)%5)*3-6,float(i/25)*3-5},rotation(seed)},{}};
        if(motion!=p::Motion::static_body)state.velocity.linear={uniform(seed,-1,1),uniform(seed,-1,1),uniform(seed,-1,1)};
        p::Collider3D shape{};
        if(i%3==0)shape=sphere(uniform(seed,.2f,.9f));
        else if(i%3==1)shape=box({uniform(seed,.2f,.9f),uniform(seed,.2f,.9f),uniform(seed,.2f,.9f)});
        else shape={p::Shape3D::capsule_y,{uniform(seed,.2f,.5f),uniform(seed,.2f,.9f),0},0};
        check(backend.add(opaque,i,b,shape,state,i%6==0),"actual native mixed body");
    }
    const p::BackendCompoundChild3D children[]{{box({.4f,.7f,.5f}),{{-1.6f,0,0},{0,0,0,1}}},{sphere(.45f),{{1.4f,0,0},{0,0,0,1}}}};
    check(backend.add_compound(opaque,count-4,body(p::Motion::static_body,1,7),{{{0,0,8},{0,0,0,1}},{}},children,2,false),"actual compound");
    check(backend.add_compound(opaque,count-3,body(p::Motion::static_body,2,7),{{{3,1,8},rotation(seed)},{}},children,2,true),"actual rotated sensor compound");
    constexpr a::MeshVertex vertices[]{{{0,0,0},{1,1,1},{0,1,0}},{{2,0,0},{1,1,1},{0,1,0}},{{0,2,0},{1,1,1},{0,1,0}},{{0,0,2},{1,1,1},{0,1,0}}};
    constexpr uint32_t tetra_indices[]{0,2,1,0,1,3,0,3,2,1,2,3},triangle_indices[]{0,3,1};
    const a::MeshData tetra{4,1,12,false,vertices,tetra_indices,{0,0,0},{2,2,2}},tri{4,1,3,false,vertices,triangle_indices,{0,0,0},{2,2,2}};
    check(backend.add_mesh(opaque,count-2,0,body(p::Motion::static_body,4,7),{p::Shape3D::convex_mesh,{},0},{{{-5,0,7},rotation(seed)},{}},tetra,false),"actual native convex target");
    check(backend.add_mesh(opaque,count-1,1,body(p::Motion::static_body,4,7),{p::Shape3D::triangle_mesh,{},0},{{{5,0,7},{0,0,0,1}},{}},tri,false),"actual native triangle target");
    check(backend.step(opaque,1.f/60.f),"actual native committed poses");
    const p::OverlapQuery3D all{box({15,15,15}),{{},{0,0,0,1}},7,7,p::SensorRayMode::include};
    uint32_t stopped{};check(backend.query_overlap(opaque,all,UINT32_MAX,stop_after_one,&stopped)&&stopped==1,"native callback early stop never emits twice");
    bool full[count]{};Seen full_seen{full,count};
    check(backend.query_overlap(opaque,all,UINT32_MAX,collect,&full_seen)&&full_seen.valid&&full_seen.count==count,"all real roots once after stop");
    constexpr uint32_t queries=10000;
    uint32_t nonempty=0,empty=0,total=0,special[4]{},boundary_hits=0;
    for(uint32_t i=0;i<2*queries;++i){
        p::OverlapQuery3D q{};q.pose={{uniform(seed,-9,9),uniform(seed,-9,9),uniform(seed,-9,10)},rotation(seed)};
        q.group=1u<<(random_next(seed)%3);q.mask=random_next(seed)%8;q.sensors=p::SensorRayMode(random_next(seed)%3);
        if(i%3==0)q.shape=sphere(uniform(seed,.05f,4));
        else if(i%3==1)q.shape=box({uniform(seed,.05f,3),uniform(seed,.05f,3),uniform(seed,.05f,3)});
        else q.shape={p::Shape3D::capsule_y,{uniform(seed,.05f,2),uniform(seed,.05f,2),0},0};
        if(i>=queries){
            // Probe immediately around a genuine native target bounding feature
            // and near its interior, including rotated/compound/mesh shapes.
            const uint32_t slot=random_next(seed)%count;const auto *target=w.slots[slot].body;
            btVector3 lo,hi;target->getCollisionShape()->getAabb(target->getWorldTransform(),lo,hi);
            btVector3 at=target->getWorldTransform().getOrigin();const uint32_t axis=random_next(seed)%3;
            const float radius=uniform(seed,.01f,1.f);
            at[axis]=(i%2?hi[axis]+radius:lo[axis]-radius)+uniform(seed,-.02f,.02f);
            q.pose.translation=d::vector(at);q.shape=sphere(radius);q.group=q.mask=7;q.sensors=p::SensorRayMode::include;
        }
        const uint32_t ignore=i%4==0?random_next(seed)%count:UINT32_MAX;
        bool expected[count]{},actual[count]{};exhaustive(w,q,ignore,expected);Seen seen{actual,count};
        check(backend.query_overlap(opaque,q,ignore,collect,&seen)&&seen.valid,"unique actual volume results");
        for(uint32_t slot=0;slot<count;++slot)if(expected[slot]!=actual[slot]){
            fprintf(stderr,"volume mismatch query=%u slot=%u expected=%d actual=%d at=(%.9f %.9f %.9f) shape=%u\n",i,slot,int(expected[slot]),int(actual[slot]),double(q.pose.translation.x),double(q.pose.translation.y),double(q.pose.translation.z),unsigned(q.shape.shape));exit(1);
        }
        if(i<queries){if(seen.count){++nonempty;total+=seen.count;}else ++empty;for(uint32_t k=0;k<4;++k)special[k]+=actual[count-4+k];}
        else boundary_hits+=seen.count;
    }
    check(nonempty&&empty&&boundary_hits&&special[0]&&special[1]&&special[2]&&special[3],"nonvacuous real mixed and boundary coverage");
    printf("3D native differential: %u exact mixed volumes; %u nonempty/%u empty, %u roots, compound %u/%u hull %u triangle %u; %u boundary queries %u roots\n",
        queries,nonempty,empty,total,special[0],special[1],special[2],special[3],queries,boundary_hits);
    backend.destroy(opaque);
}
}
int main(){matches_exhaustive();}
