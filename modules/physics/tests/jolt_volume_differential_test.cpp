#include "test_fixture.hpp"
#include "../src/jolt_internal.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>

namespace p=veingine::physics;
namespace d=veingine::physics::jolt_detail;
using namespace veingine::physics::test;
namespace {
uint32_t random_next(uint32_t &state){state^=state<<13;state^=state>>17;state^=state<<5;return state;}
float uniform(uint32_t &state,float lo,float hi){return lo+(hi-lo)*float(random_next(state)>>8)*(1.f/16777216.f);}
s::Quaternion rotation(uint32_t &seed){
    const JPH::Vec3 axis(uniform(seed,.1f,1),uniform(seed,.1f,1),uniform(seed,.1f,1));
    return d::engine_rotation(JPH::Quat::sRotation(axis.Normalized(),uniform(seed,-3,3)));
}
p::Collider3D random_shape(uint32_t &seed,uint32_t kind,float upper){
    if(kind==0)return sphere(uniform(seed,.05f,upper));
    if(kind==1)return box({uniform(seed,.05f,upper),uniform(seed,.05f,upper),uniform(seed,.05f,upper)});
    return {p::Shape3D::capsule_y,{uniform(seed,.05f,upper),uniform(seed,.05f,upper),0},0};
}
struct NativeTouch final : JPH::CollideShapeCollector {
    bool hit{};
    void AddHit(const JPH::CollideShapeResult &r) override{
        check(isfinite(r.mPenetrationDepth),"finite native penetration");hit|=r.mPenetrationDepth>=0;
    }
};
// Exhaustive oracle evaluates every real filtered shape pair with Jolt's
// narrowphase. No candidate AABB, shortcut, root stage or shared visitor.
void exhaustive(const d::Context &w,const p::OverlapQuery3D &q,uint32_t ignored,bool *out){
    check(d::primitive(q.shape,[&]<class S>(auto... args){
        S source(args...);source.SetEmbedded();
        const auto origin=d::position(q.pose.translation);
        const auto pose=JPH::RMat44::sRotationTranslation(d::rotation(q.pose.rotation),origin);
        const JPH::CollideShapeSettings settings;
        for(uint32_t i=0;i<w.capacity;++i){
            if(i==ignored||!d::valid_slot(w,i))continue;
            JPH::BodyLockRead lock(w.system.GetBodyLockInterface(),w.slots[i]);
            check(lock.Succeeded(),"oracle body lock");
            const auto &body=lock.GetBody();
            const uint64_t bits=d::unpack(body.GetObjectLayer());
            if(!(uint32_t(bits)&q.mask)||!(uint32_t(bits>>32)&q.group))continue;
            const auto transformed=body.GetTransformedShape();lock.ReleaseLock();
            NativeTouch native;
            transformed.CollideShape(&source,JPH::Vec3::sOne(),pose,settings,origin,native);
            out[i]=native.hit;
        }
        return true;
    }),"oracle source");
}
struct Seen{bool *hits;uint32_t capacity,count{};bool valid{true};};
bool collect(void *opaque,uint32_t slot){
    auto &s=*static_cast<Seen *>(opaque);
    if(slot>=s.capacity||s.hits[slot]){s.valid=false;return false;}
    s.hits[slot]=true;++s.count;return true;
}
bool stop(void *opaque,uint32_t){++*static_cast<uint32_t *>(opaque);return false;}
void differential(){
    constexpr uint32_t count=64,queries=5000;
    auto cfg=config(count);cfg.gravity={};cfg.max_query_hits=count;
    cfg.solver_resources={1024,1024,1024*1024};
    const auto backend=p::jolt_backend();void *opaque=backend.create(cfg);check(opaque,"native differential world");
    auto &w=*static_cast<d::Context *>(opaque);
    uint32_t seed=0x9b2d8e17u;
    for(uint32_t i=0;i<count;++i){
        const auto motion=i%7==0?p::Motion3D::dynamic_body:i%9==0?p::Motion3D::kinematic_body:p::Motion3D::static_body;
        const auto b=body(motion,1u<<(i%3),i%4?7u:3u);
        p::BodyState3D state{{{float(i%4)*3-4.5f,float((i/4)%4)*3-4.5f,float(i/16)*3-4.5f},rotation(seed)},{}};
        if(motion!=p::Motion3D::static_body)state.velocity.linear={uniform(seed,-1,1),uniform(seed,-1,1),uniform(seed,-1,1)};
        const auto shape=random_shape(seed,i%3,.9f);
        check(backend.add(opaque,i,b,shape,state,false),"actual mixed native body");
    }
    check(backend.step(opaque,1.f/60.f),"committed native pose");
    const p::OverlapQuery3D all{box({10,10,10}),{{},{0,0,0,1}},7,7};
    uint32_t stopped{};check(backend.query_overlap(opaque,all,UINT32_MAX,stop,&stopped)&&stopped==1,"native callback early stop");
    bool full[count]{};Seen full_seen{full,count};
    check(backend.query_overlap(opaque,all,UINT32_MAX,collect,&full_seen)&&full_seen.valid&&full_seen.count==count,"all roots unique");
    uint32_t nonempty=0,empty=0,total=0,boundary=0;
    for(uint32_t i=0;i<2*queries;++i){
        p::OverlapQuery3D q{random_shape(seed,i%3,3),{{uniform(seed,-8,8),uniform(seed,-8,8),uniform(seed,-8,8)},rotation(seed)},
            1u<<(random_next(seed)%3),random_next(seed)%8};
        if(i>=queries){
            const auto slot=random_next(seed)%count;JPH::BodyLockRead lock(w.system.GetBodyLockInterface(),w.slots[slot]);
            check(lock.Succeeded(),"actual boundary reference");const auto &body=lock.GetBody();
            const auto bounds=body.GetWorldSpaceBounds();auto at=body.GetCenterOfMassPosition();
            const uint32_t axis=random_next(seed)%3;const float radius=uniform(seed,.01f,1.f);
            at.SetComponent(axis,(i%2?bounds.mMax[axis]+radius:bounds.mMin[axis]-radius)+uniform(seed,-.02f,.02f));
            q.pose.translation=d::engine_position(at);q.shape=sphere(radius);q.group=q.mask=7;
        }
        const uint32_t ignored=i%4==0?random_next(seed)%count:UINT32_MAX;
        bool expected[count]{},actual[count]{};exhaustive(w,q,ignored,expected);Seen seen{actual,count};
        check(backend.query_overlap(opaque,q,ignored,collect,&seen)&&seen.valid,"actual native unique volume");
        for(uint32_t slot=0;slot<count;++slot)if(expected[slot]!=actual[slot]){
            fprintf(stderr,"Jolt volume mismatch query=%u slot=%u expected=%d actual=%d at=(%.9f %.9f %.9f) shape=%u\n",i,slot,int(expected[slot]),int(actual[slot]),double(q.pose.translation.x),double(q.pose.translation.y),double(q.pose.translation.z),unsigned(q.shape.shape));exit(1);
        }
        if(i<queries){if(seen.count){++nonempty;total+=seen.count;}else ++empty;}else boundary+=seen.count;
    }
    check(nonempty&&empty&&boundary,"nonvacuous mixed and boundary coverage");
    printf("Jolt differential: %u mixed queries, %u nonempty/%u empty, %u roots; %u boundary queries %u roots\n",queries,nonempty,empty,total,queries,boundary);
    backend.destroy(opaque);
}
}
int main(){differential();}
