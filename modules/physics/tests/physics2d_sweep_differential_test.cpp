#include "fixture2d.hpp"
#include "../src/box2d_internal.hpp"
#include <box2d/b2_distance.h>
namespace p=veingine::physics;namespace d=veingine::physics::detail;
using namespace veingine::physics::test;
namespace {
uint32_t random_next(uint32_t &state){state^=state<<13;state^=state>>17;state^=state<<5;return state;}
float uniform(uint32_t &state,float lo,float hi){return lo+(hi-lo)*float(random_next(state)>>8)*(1.f/16777216.f);}
bool prefer(const p::BackendHit2D &a,const p::BackendHit2D &b){
    if(!b.hit)return true;
    if(a.fraction!=b.fraction)return a.fraction<b.fraction;
    if(a.slot!=b.slot)return a.slot<b.slot;
    if(a.position.x!=b.position.x)return a.position.x<b.position.x;
    if(a.position.y!=b.position.y)return a.position.y<b.position.y;
    if(a.normal.x!=b.normal.x)return a.normal.x<b.normal.x;
    return a.normal.y<b.normal.y;
}
// Deliberately slow independent oracle. Enumerate actual native fixtures
// and child indices, no broadphase, no slicing, no dedup or AABB pruning.
// Same documented native linear cast and initial-overlap contract.
p::BackendHit2D exhaustive(const d::NativeWorld2D &native,const p::Sweep2D &query,uint32_t ignore){
    b2PolygonShape box;b2CircleShape circle;b2EdgeShape edge;
    const auto *source=d::native_shape({query.shape,{},query.polygon},box,circle,edge);
    check(source,"actual source geometry");
    b2ShapeCastInput in{};in.proxyB.Set(source,0);in.transformB.Set(d::native(query.from),query.angle);
    in.translationB=d::native(query.to)-d::native(query.from);
    p::BackendHit2D best{};
    for(auto *body=native.world->GetBodyList();body;body=body->GetNext()){
        const auto slot=d::body_slot(native,body);check(slot!=UINT32_MAX,"real native root slot");
        if(slot==ignore)continue;
        in.transformA=body->GetTransform();
        for(auto *f=body->GetFixtureList();f;f=f->GetNext()){
            const auto filters=f->GetFilterData();
            if(!p::sensor_ray_matches(query.sensors,f->IsSensor())||!(uint32_t(filters.categoryBits)&query.mask)||
                !(uint32_t(filters.maskBits)&query.group))continue;
            const auto *target=f->GetShape();
            for(int32 child=0;child<target->GetChildCount();++child){
                if(b2TestOverlap(target,child,source,0,in.transformA,in.transformB))continue;
                in.proxyA.Set(target,child);b2ShapeCastOutput h{};
                if(!b2ShapeCast(&h,&in))continue;
                const p::BackendHit2D candidate{slot,h.lambda,d::engine(h.point),d::engine(h.normal),true};
                if(prefer(candidate,best))best=candidate;
            }
        }
    }
    return best;
}
// Independent exhaustive volume oracle: no native tree pruning,
// no stamps, no result ordering assumptions. True fixture-child geometry.
void exhaustive_volume(const d::NativeWorld2D &native,const p::OverlapQuery2D &query,uint32_t ignore,bool *out){
    b2PolygonShape box;b2CircleShape circle;b2EdgeShape edge;
    const auto *source=d::native_shape({query.shape,{},query.polygon},box,circle,edge);check(source,"actual volume geometry");
    b2Transform pose;pose.Set(d::native(query.pose.position),query.pose.angle);
    for(auto *body=native.world->GetBodyList();body;body=body->GetNext()){
        const auto slot=d::body_slot(native,body);check(slot!=UINT32_MAX,"real native root slot");
        if(slot==ignore)continue;
        for(auto *f=body->GetFixtureList();f&&!out[slot];f=f->GetNext()){
            const auto filters=f->GetFilterData();
            if(!p::sensor_ray_matches(query.sensors,f->IsSensor())||!(uint32_t(filters.categoryBits)&query.mask)||
                !(uint32_t(filters.maskBits)&query.group))continue;
            const auto *target=f->GetShape();
            for(int32 child=0;child<target->GetChildCount();++child){
                if(b2TestOverlap(target,child,source,0,body->GetTransform(),pose)){out[slot]=true;break;}
            }
        }
    }
}
struct SeenVolume {bool *hits;uint32_t cap,count{};bool valid{true};};
bool collect_volume(void *opaque,uint32_t slot){
    auto &seen=*static_cast<SeenVolume *>(opaque);
    if(slot>=seen.cap||seen.hits[slot]){seen.valid=false;return false;}
    seen.hits[slot]=true;++seen.count;return true;
}
void ordinary_query_memory(){
    auto cfg=config2(128);cfg.max_query_hits=1;cfg.gravity={};const auto backend=p::box2d_backend();
    void *opaque=backend.create(cfg);check(opaque,"ordinary query world");
    const auto &native=*static_cast<d::NativeWorld2D *>(opaque);
    check(!native.overlap_stamp,"no native stamp just for enabled query capacity");
    check(backend.add(opaque,0,body(p::Motion::static_body),circle(.4f),{{{},0},{}},false)&&backend.step(opaque,1.f/60.f),"ordinary native body");
    bool hits[128]{};SeenVolume seen{hits,128};const p::OverlapQuery2D q{circle(.2f),{{},0},1,1};
    check(backend.query_overlap(opaque,q,UINT32_MAX,collect_volume,&seen)&&seen.count==1&&seen.valid&&!native.overlap_stamp,"ordinary single-proxy volume allocates no stamp");
    backend.destroy(opaque);
}
void matches_exhaustive(){
    constexpr uint32_t count=100;
    auto config=config2(count);config.gravity={};config.compounds={2,4,2};config.max_query_hits=count;
    // Native backend fixture is already validated here; variable chain
    // uses actual authored native vertices (no fake bounding shape).
    config.chains.max_chains=1;config.chains.max_vertices=65;config.chains.max_segments=64;
    const auto backend=p::box2d_backend();void *opaque=backend.create(config);check(opaque,"native oracle world");
    auto &native=*static_cast<d::NativeWorld2D *>(opaque);
    const p::Polygon2D triangle{3,{{-.4f,-.2f},{.8f,-.2f},{-.4f,.7f}}};
    uint32_t seed=0x9b2d8e17u;
    for(uint32_t i=0;i<count-3;++i){
        const auto motion=i%7==0?p::Motion::dynamic_body:i%9==0?p::Motion::kinematic_body:p::Motion::static_body;
        const auto b=body(motion,1u<<(i%3),i%4?7u:3u);
        p::BodyState2D state{{{float(i%10)*3-14, float(i/10)*3-14},uniform(seed,-3,3)},{}};
        if(motion!=p::Motion::static_body)state.velocity.linear={uniform(seed,-1,1),uniform(seed,-1,1)};
        const bool sensor=i%6==0;
        bool ok=false;
        if(i%4==0)ok=backend.add_polygon(opaque,i,b,state,triangle,sensor);
        else if(i%4==1)ok=backend.add(opaque,i,b,rectangle({.35f,.7f}),state,sensor);
        else if(i%4==2)ok=backend.add(opaque,i,b,circle(.45f),state,sensor);
        else if(motion==p::Motion::dynamic_body)ok=backend.add(opaque,i,b,circle(.3f),state,sensor);
        else ok=backend.add(opaque,i,b,{p::Shape2D::edge,{.8f,0}},state,sensor);
        check(ok,"actual native mixed shape");
    }
    const p::BackendCompoundChild2D child[]{{rectangle({.3f,.6f}),{{-.8f,0},.2f}},
        {{p::Shape2D::polygon,{}},{{.8f,0},-.4f},&triangle}};
    check(backend.add_compound(opaque,count-3,body(p::Motion::static_body,1,7),{{{0,0},.5f},{}},child,2,false)&&
        backend.add_compound(opaque,count-2,body(p::Motion::static_body,2,7),{{{5,3},-.4f},{}},child,2,true),"real compound target and sensor");
    veingine::assets::ChainPoint2D vertices[65]{};
    for(uint32_t i=0;i<65;++i)vertices[i]={16.f-float(i)*.5f,float(i%4)*.1f};
    const veingine::assets::ChainData2D chain{vertices,65,veingine::assets::ChainKind2D::open,{17,0},{-17,0}};
    check(backend.add_chain(opaque,count-1,body(p::Motion::static_body,4,7),{{{0,17},0},{}},chain),"actual native chain children");
    check(backend.step(opaque,1.f/60.f),"actual native committed poses");
    constexpr uint32_t queries=10000;
    uint32_t hits=0,misses=0,diagonal=0,chain_hits=0;
    for(uint32_t i=0;i<queries;++i){
        p::Sweep2D q{};q.from={uniform(seed,-21,21),uniform(seed,-21,21)};q.to={uniform(seed,-21,21),uniform(seed,-21,21)};
        if(i%5==0)q.to.x=q.from.x;
        else if(i%5==1)q.to.y=q.from.y;
        else ++diagonal;
        q.angle=uniform(seed,-3,3);q.group=1u<<(random_next(seed)%3);q.mask=random_next(seed)%8;
        q.sensors=p::SensorRayMode(random_next(seed)%3);
        if(i%3==0)q.shape=circle(uniform(seed,.05f,.6f));
        else if(i%3==1)q.shape=rectangle({uniform(seed,.05f,.7f),uniform(seed,.05f,.7f)});
        else {q.shape={p::Shape2D::polygon,{}};q.polygon=&triangle;}
        const uint32_t ignore=i%4==0?random_next(seed)%count:UINT32_MAX;
        const auto expected=exhaustive(native,q,ignore);
        p::BackendHit2D actual{};
        check(backend.sweep(opaque,q,ignore,&actual),"native optimized query");
        if(actual.hit!=expected.hit||(actual.hit&&(actual.slot!=expected.slot||actual.fraction!=expected.fraction||
            actual.position.x!=expected.position.x||actual.position.y!=expected.position.y||
            actual.normal.x!=expected.normal.x||actual.normal.y!=expected.normal.y))){
            fprintf(stderr,"native sweep mismatch query=%u from=(%.8f %.8f) to=(%.8f %.8f) angle=%.8f shape=%u group=%u mask=%u sensors=%u ignore=%u actual=(%d %u %.8f) expected=(%d %u %.8f)\n",i,
                double(q.from.x),double(q.from.y),double(q.to.x),double(q.to.y),double(q.angle),unsigned(q.shape.shape),q.group,q.mask,unsigned(q.sensors),ignore,
                int(actual.hit),actual.slot,double(actual.fraction),int(expected.hit),expected.slot,double(expected.fraction));exit(1);
        }
        if(actual.hit){++hits;if(actual.slot==count-1)++chain_hits;}else ++misses;
    }
    check(hits&&misses&&chain_hits&&diagonal,"nonvacuous real mixed query coverage");
    printf("2D differential actual native fixtures: %u exact casts, %u hits / %u misses / %u chain hits, %u diagonal; all slot/fraction/point/normal equal exhaustive native oracle\n",queries,hits,misses,chain_hits,diagonal);
    uint32_t volume_queries=10000,nonempty=0,empty=0,volume_hits=0,volume_chain_hits=0;
    // Force wrap of the one shared native sensor/volume dedup epoch.
    check(native.overlap_stamp,"actual multi-proxy query stamp storage");native.overlap_epoch=UINT32_MAX;
    p::OverlapQuery2D all{{p::Shape2D::circle,{40,0}},{{},0},7,7,p::SensorRayMode::include};
    bool all_hits[count]{};SeenVolume all_seen{all_hits,count};
    check(backend.query_overlap(opaque,all,UINT32_MAX,collect_volume,&all_seen)&&all_seen.valid&&all_seen.count==count&&native.overlap_epoch==1,"native stamp wraps safely and unique all-root selection");
    for(uint32_t i=0;i<volume_queries;++i){
        p::OverlapQuery2D q{};q.pose={{uniform(seed,-21,21),uniform(seed,-21,21)},uniform(seed,-3,3)};
        q.group=1u<<(random_next(seed)%3);q.mask=random_next(seed)%8;q.sensors=p::SensorRayMode(random_next(seed)%3);
        if(i%3==0)q.shape=circle(uniform(seed,.05f,7.f));
        else if(i%3==1)q.shape=rectangle({uniform(seed,.05f,5.f),uniform(seed,.05f,5.f)});
        else {q.shape={p::Shape2D::polygon,{}};q.polygon=&triangle;}
        const uint32_t ignore=i%4==0?random_next(seed)%count:UINT32_MAX;
        bool expected[count]{},actual[count]{};exhaustive_volume(native,q,ignore,expected);SeenVolume seen{actual,count};
        check(backend.query_overlap(opaque,q,ignore,collect_volume,&seen)&&seen.valid,"unique native volume results");
        for(uint32_t slot=0;slot<count;++slot)if(actual[slot]!=expected[slot]){
            fprintf(stderr,"volume mismatch query=%u slot=%u expected=%d actual=%d\n",i,slot,int(expected[slot]),int(actual[slot]));exit(1);
        }
        if(seen.count){++nonempty;volume_hits+=seen.count;if(actual[count-1])++volume_chain_hits;}else ++empty;
    }
    check(nonempty&&empty&&volume_chain_hits,"nonvacuous native volume oracle");
    printf("2D volume differential actual native fixtures: %u exact queries, %u nonempty/%u empty, %u unique root hits, %u chain queries; same exhaustive set, stamp rollover tested\n",volume_queries,nonempty,empty,volume_hits,volume_chain_hits);
    constexpr uint32_t boundary_queries=10000;
    uint32_t boundary_hits=0;
    for(uint32_t i=0;i<boundary_queries;++i){
        const auto slot=random_next(seed)%count;auto *f=native.bodies[slot]->GetFixtureList();
        const auto *shape=f->GetShape();const int32 child=int32(random_next(seed)%uint32_t(shape->GetChildCount()));
        b2DistanceProxy target;target.Set(shape,child);const auto center=b2Mul(f->GetBody()->GetTransform(),target.GetVertex(0));
        const float radius=uniform(seed,.01f,1.f),offset=radius+uniform(seed,-.02f,.02f);
        const float angle=uniform(seed,-3,3);
        const auto at=center+offset*b2Vec2(cosf(angle),sinf(angle));
        p::OverlapQuery2D q{circle(radius),{d::engine(at),angle},7,7,p::SensorRayMode::include};
        if(i%3==1)q.shape=rectangle({radius,radius*.5f});
        if(i%3==2){q.shape={p::Shape2D::polygon,{}};q.polygon=&triangle;}
        bool expected[count]{},actual[count]{};exhaustive_volume(native,q,UINT32_MAX,expected);SeenVolume seen{actual,count};
        check(backend.query_overlap(opaque,q,UINT32_MAX,collect_volume,&seen)&&seen.valid,"boundary volume query");
        for(uint32_t k=0;k<count;++k)check(expected[k]==actual[k],"strict witness/native GJK boundary agreement");
        boundary_hits+=seen.count;
    }
    check(boundary_hits>0,"near-boundary coverage");
    printf("2D boundary volume differential: %u exact near-witness queries, %u actual unique hits\n",boundary_queries,boundary_hits);
    backend.destroy(opaque);
}
}
int main(){ordinary_query_memory();matches_exhaustive();}
