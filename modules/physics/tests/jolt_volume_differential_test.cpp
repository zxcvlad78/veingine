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
            if(!(uint32_t(bits)&q.mask)||!(uint32_t(bits>>32)&q.group)||!p::sensor_ray_matches(q.sensors,body.IsSensor()))continue;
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
constexpr uint32_t fixture_bodies=64;
struct PairSeen {bool roots[fixture_bodies][fixture_bodies]{};uint32_t count{};};
bool pair_seen(void *opaque,const p::BackendOverlap &row){
    auto &seen=*static_cast<PairSeen *>(opaque);
    const auto a=row.a<row.b?row.a:row.b,b=row.a<row.b?row.b:row.a;
    check(a<b&&b<fixture_bodies&&!seen.roots[a][b],"unique native pair");
    seen.roots[a][b]=true;++seen.count;return true;
}
void native_pair_oracle(const d::Context &w,const p::Backend3D &backend,void *opaque){
    PairSeen actual{};check(backend.overlaps(opaque,pair_seen,&actual),"native sensor root query");
    uint32_t expected=0;
    const JPH::CollideShapeSettings settings;
    for(uint32_t a=0;a<w.capacity;++a){
        JPH::BodyLockRead lock_a(w.system.GetBodyLockInterface(),w.slots[a]);check(lock_a.Succeeded(),"oracle source");
        const auto &ba=lock_a.GetBody();const auto sensor_a=ba.IsSensor(),dynamic_a=ba.IsDynamic();
        const auto layer_a=d::unpack(ba.GetObjectLayer());
        const JPH::RefConst<JPH::Shape> shape=ba.GetShape();const auto pose=ba.GetCenterOfMassTransform();
        lock_a.ReleaseLock();
        for(uint32_t b=a+1;b<w.capacity;++b){
            JPH::BodyLockRead lock_b(w.system.GetBodyLockInterface(),w.slots[b]);check(lock_b.Succeeded(),"oracle target");
            const auto &bb=lock_b.GetBody();const auto layer_b=d::unpack(bb.GetObjectLayer());
            if(!(sensor_a||bb.IsSensor())||!(dynamic_a||bb.IsDynamic())||
               !(uint32_t(layer_a)&uint32_t(layer_b>>32))||!(uint32_t(layer_b)&uint32_t(layer_a>>32))){
                check(!actual.roots[a][b],"excluded actual pair");continue;
            }
            const auto target=bb.GetTransformedShape();lock_b.ReleaseLock();
            NativeTouch native;target.CollideShape(shape.GetPtr(),JPH::Vec3::sOne(),pose,settings,pose.GetTranslation(),native);
            check(actual.roots[a][b]==native.hit,"sensor pair matches exhaustive native narrowphase");
            expected+=native.hit;
        }
    }
    check(expected==actual.count&&expected>0,"nonvacuous native pair oracle");
    printf("Jolt final-pose pair oracle: %u exact pairs\n",expected);
}
void batch_lifecycle(){
    auto cfg=config(12);cfg.gravity={};cfg.solver_resources={128,128,1024*1024};
    const auto backend=p::jolt_backend();void *opaque=backend.create(cfg);check(opaque,"native batch world");
    auto &w=*static_cast<d::Context *>(opaque);auto &native=w.system.GetBodyInterface();
    check(!w.pending_capacity&&!w.pending_bodies,"empty world has no insertion scratch");
    const auto solid=body(p::Motion3D::static_body),kin=body(p::Motion3D::kinematic_body),dynamic=body(p::Motion3D::dynamic_body);
    auto at=[](float x){return p::BodyState3D{{{x,0,0},{0,0,0,1}},{}};};
    auto add=[&](uint32_t slot,const p::RigidBody3D &b,float x,bool sensor=false){
        check(backend.add(opaque,slot,b,sphere(.4f),at(x),sensor),"actual staged native body");
    };
    add(0,solid,0);
    check(w.pending_count==1&&!w.pending_dynamic&&!w.pending_dynamic_capacity,
        "static-only batch does not allocate activation list");
    add(1,dynamic,3);add(2,kin,6);add(3,dynamic,9);
    add(4,solid,12,true);add(5,dynamic,12.5f);
    check(w.pending_dynamic_count==3&&w.pending_count==6&&w.pending_capacity>=6&&w.pending_capacity<=w.capacity&&
        w.pending_dynamic_capacity>=3&&w.pending_dynamic_capacity<=w.capacity,
        "bounded mixed batch grows by actual pending inserts");
    for(uint32_t i=0;i<6;++i)check(!native.IsAdded(w.slots[i]),"not inserted one at a time");
    check(backend.write(opaque,1,at(4))&&backend.write(opaque,2,at(7)),"update staged native poses without insertion");
    p::BodyState3D state{};check(backend.read(opaque,1,&state)&&state.pose.translation.x==4&&
        w.pending_dynamic_count==3&&w.pending_count==6,"read staged pose without publishing broadphase");
    p::BackendHit3D hit{};
    check(backend.raycast(opaque,{{4,2,0},{4,-2,0},1,1},&hit)&&hit.hit&&hit.slot==1,"ray publishes actual moved pending body");
    check(!w.pending_count&&!w.pending_dynamic_count,"ray closes insertion batch");
    for(uint32_t i=0;i<6;++i)
        check(native.IsAdded(w.slots[i])&&native.IsActive(w.slots[i])==(i==1||i==3||i==5),"native activation policy and membership preserved");
    const auto *active=w.system.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
    check(w.system.GetNumActiveBodies(JPH::EBodyType::RigidBody)==3&&
        active[0]==w.slots[1]&&active[1]==w.slots[3]&&active[2]==w.slots[5],
        "native active list preserves original dynamic creation order");
    check(backend.raycast(opaque,{{3,2,0},{3,-2,0},1,1},&hit)&&!hit.hit,"no stale pre-write bounds");
    PairSeen pairs{};check(backend.overlaps(opaque,pair_seen,&pairs)&&pairs.count==1&&pairs.roots[4][5],"actual mixed sensor pair");
    add(6,solid,18);add(7,kin,21);
    p::Sweep3D cast{sphere(.2f),{18,2,0},{18,-2,0},{0,0,0,1},1,1};
    check(backend.sweep(opaque,cast,UINT32_MAX,&hit)&&hit.hit&&hit.slot==6&&
        native.IsAdded(w.slots[7])&&!native.IsActive(w.slots[7]),"sweep publishes next inactive batch");
    add(8,dynamic,24);add(9,solid,27);
    p::OverlapQuery3D query{sphere(.6f),{{24,0,0},{0,0,0,1}},1,1};
    bool hits[12]{};Seen seen{hits,12};
    check(backend.query_overlap(opaque,query,UINT32_MAX,collect,&seen)&&seen.count==1&&hits[8]&&native.IsAdded(w.slots[9]),
        "volume publishes subsequent mixed batch");
    add(10,solid,30,true);add(11,dynamic,30.5f);
    pairs={};check(backend.overlaps(opaque,pair_seen,&pairs)&&pairs.count==2&&pairs.roots[10][11],"overlaps publishes pending sensor and mover");
    backend.remove(opaque,10);backend.remove(opaque,11);
    add(10,solid,33,true);add(11,dynamic,33.5f);
    const auto retired=w.slots[10];backend.remove(opaque,10);
    check(!d::valid_slot(w,10)&&!native.IsAdded(retired)&&native.IsAdded(w.slots[11]),"remove a pending sensor without stale native membership");
    add(10,kin,36);check(w.slots[10]!=retired,"native generation changed on reuse");
    check(backend.apply_load(opaque,11,{{},{},{2,0,0},{}})&&backend.read(opaque,11,&state)&&
        fabsf(state.velocity.linear.x-1)<1e-5f&&native.IsAdded(w.slots[10]),"load flushes new batch before native activation");
    check(backend.step(opaque,1.f/60.f)&&backend.read(opaque,11,&state)&&state.pose.translation.x>33.5f,
        "actual native update with queued insertion and one-shot impulse");
    check(backend.raycast(opaque,{{36,2,0},{36,-2,0},1,1},&hit)&&hit.hit&&hit.slot==10,"new generation is queryable");
    const auto retained=w.pending_capacity;
    backend.remove(opaque,10);add(10,kin,39);
    check(w.pending_capacity==retained&&w.pending_count==1&&!w.pending_dynamic_count&&!native.IsAdded(w.slots[10]),"reuse scratch and retain uninstalled body");
    backend.remove(opaque,11);
    check(w.pending_count==1&&!native.IsAdded(w.slots[10]),"retire installed body without flushing unrelated pending ID");
    backend.remove(opaque,10);
    add(10,kin,39);add(11,dynamic,42);
    auto moving=at(42);moving.velocity.linear={2,0,0};
    check(backend.write(opaque,11,moving)&&backend.read(opaque,11,&state)&&state.velocity.linear.x==2&&
        !native.IsAdded(w.slots[11])&&w.pending_dynamic_count==1,
        "moving dynamic body can be destroyed before native publication");
    backend.destroy(opaque); // must release pending bodies and installed bodies without inserting again
    printf("Jolt mixed batch lifecycle: pending write/read, all four query paths, loads, removal/reuse, early teardown; %u scratch IDs\n",retained);
}
void differential(bool sensors){
    constexpr uint32_t count=fixture_bodies,queries=5000;
    auto cfg=config(count);cfg.gravity={};cfg.max_query_hits=count;
    cfg.solver_resources={1024,1024,1024*1024};
    const auto backend=p::jolt_backend();void *opaque=backend.create(cfg);check(opaque,"native differential world");
    auto &w=*static_cast<d::Context *>(opaque);
    uint32_t seed=0x9b2d8e17u;
    for(uint32_t i=0;i<count;++i){
        const auto motion=i%7==0?p::Motion3D::dynamic_body:i%9==0?p::Motion3D::kinematic_body:p::Motion3D::static_body;
        const auto b=body(motion,1u<<(i%3),i%4?7u:3u);
        const float spacing=sensors?1.2f:3.f;
        p::BodyState3D state{{{float(i%4)*spacing-1.5f*spacing,float((i/4)%4)*spacing-1.5f*spacing,float(i/16)*spacing-1.5f*spacing},rotation(seed)},{}};
        if(motion==p::Motion3D::dynamic_body)state.velocity.linear={uniform(seed,-1,1),uniform(seed,-1,1),uniform(seed,-1,1)};
        const auto shape=random_shape(seed,i%3,.9f);
        check(backend.add(opaque,i,b,shape,state,sensors&&i%3==0),"actual mixed native body");
    }
    check(backend.step(opaque,1.f/60.f),"committed native pose");
    if(sensors)native_pair_oracle(w,backend,opaque);
    const p::OverlapQuery3D all{box({10,10,10}),{{},{0,0,0,1}},7,7,p::SensorRayMode::include};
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
        if(sensors)q.sensors=p::SensorRayMode(i%3);
        const uint32_t ignored=i%4==0?random_next(seed)%count:UINT32_MAX;
        bool expected[count]{},actual[count]{};exhaustive(w,q,ignored,expected);Seen seen{actual,count};
        check(backend.query_overlap(opaque,q,ignored,collect,&seen)&&seen.valid,"actual native unique volume");
        for(uint32_t slot=0;slot<count;++slot)if(expected[slot]!=actual[slot]){
            fprintf(stderr,"Jolt volume mismatch query=%u slot=%u expected=%d actual=%d at=(%.9f %.9f %.9f) shape=%u\n",i,slot,int(expected[slot]),int(actual[slot]),double(q.pose.translation.x),double(q.pose.translation.y),double(q.pose.translation.z),unsigned(q.shape.shape));exit(1);
        }
        if(i<queries){if(seen.count){++nonempty;total+=seen.count;}else ++empty;}else boundary+=seen.count;
    }
    check(nonempty&&empty&&boundary,"nonvacuous mixed and boundary coverage");
    printf("Jolt differential (%s): %u mixed queries, %u nonempty/%u empty, %u roots; %u boundary queries %u roots\n",sensors?"sensor selectors":"solid",queries,nonempty,empty,total,queries,boundary);
    backend.destroy(opaque);
}
}
int main(){batch_lifecycle();differential(false);differential(true);}
