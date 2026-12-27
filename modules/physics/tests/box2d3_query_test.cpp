#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "../src/box2d3_internal.hpp"
#include <float.h>

namespace p=veingine::physics;
namespace d=veingine::physics::box2d3_detail;
using namespace veingine::physics::test;
namespace {
constexpr uint32_t bodies=96,queries=10000;
uint32_t random_next(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
float uniform(uint32_t &seed,float lo,float hi){return lo+(hi-lo)*float(random_next(seed)>>8)*(1.f/16777216.f);}
struct NativeTarget {
    b2Circle circle{};
    b2Polygon box{};
    b2Transform transform{};
    b2Filter filter{};
    bool is_circle{},sensor{};
};
b2ShapeProxy source_proxy(const p::Collider2D &s,const p::Polygon2D *polygon,p::Pose2D pose){
    // Independent authoring oracle: construct actual world-space vertices
    // directly rather than invoking the adapter's source proxy builder.
    if(s.shape==p::Shape2D::circle){
        const b2Vec2 center{pose.position.x,pose.position.y};
        return b2MakeProxy(&center,1,s.dimensions.x);
    }
    const b2Transform transform{{pose.position.x,pose.position.y},b2MakeRot(pose.angle)};
    b2Vec2 points[B2_MAX_POLYGON_VERTICES]{};
    const int count=polygon?int(polygon->count):4;
    if(polygon)for(int i=0;i<count;++i)points[i]={polygon->vertices[i].x,polygon->vertices[i].y};
    else{
        const float x=s.dimensions.x,y=s.dimensions.y;
        points[0]={-x,-y};points[1]={x,-y};points[2]={x,y};points[3]={-x,y};
    }
    for(int i=0;i<count;++i)points[i]=b2TransformPoint(transform,points[i]);
    return b2MakeProxy(points,count,0);
}
bool mask(const NativeTarget &t,uint32_t group,uint32_t mask,p::SensorRayMode mode){
    return (t.filter.categoryBits&mask)&&(t.filter.maskBits&group)&&p::sensor_ray_matches(mode,t.sensor);
}
p::BackendHit2D full_cast(const NativeTarget *targets,const b2ShapeProxy &source,p::Vec2 delta,uint32_t group,uint32_t filter,uint32_t ignore,p::SensorRayMode mode){
    p::BackendHit2D out{};
    for(uint32_t i=0;i<bodies;++i){
        const auto &t=targets[i];if(i==ignore||!mask(t,group,filter,mode))continue;
        b2ShapeCastInput input{};input.proxy=source;input.translation=b2InvRotateVector(t.transform.q,{delta.x,delta.y});input.maxFraction=1;
        for(int j=0;j<input.proxy.count;++j)input.proxy.points[j]=b2InvTransformPoint(t.transform,source.points[j]);
        const auto h=t.is_circle?b2ShapeCastCircle(&input,&t.circle):b2ShapeCastPolygon(&input,&t.box);
        if(!h.hit||h.fraction==0)continue;
        if(!out.hit||h.fraction<out.fraction||(h.fraction==out.fraction&&i<out.slot)){
            const auto point=b2TransformPoint(t.transform,h.point),normal=b2RotateVector(t.transform.q,h.normal);
            out={i,h.fraction,{point.x,point.y},{normal.x,normal.y},true};
        }
    }
    return out;
}
void full_volume(const NativeTarget *targets,const b2ShapeProxy &source,uint32_t group,uint32_t filter,uint32_t ignore,p::SensorRayMode mode,bool *out){
    for(uint32_t i=0;i<bodies;++i){
        const auto &t=targets[i];if(i==ignore||!mask(t,group,filter,mode))continue;
        b2DistanceInput input{};
        input.proxyA=source;
        input.proxyB=t.is_circle?b2MakeProxy(&t.circle.center,1,t.circle.radius):b2MakeProxy(t.box.vertices,t.box.count,t.box.radius);
        input.transformA=b2Transform_identity;input.transformB=t.transform;input.useRadii=true;
        b2SimplexCache cache{};
        // Exact pinned native 3.1.1 overlap policy: 0.1 * B2_LINEAR_SLOP.
        out[i]=b2ShapeDistance(&input,&cache,nullptr,0).distance<=.0005f;
    }
}
struct Seen {bool hits[bodies]{};uint32_t count{};bool valid{true};};
bool collect(void *opaque,uint32_t slot){
    auto &s=*static_cast<Seen *>(opaque);
    if(slot>=bodies||s.hits[slot]){s.valid=false;return false;}
    s.hits[slot]=true;++s.count;return true;
}
bool one(void *opaque,uint32_t){++*static_cast<uint32_t *>(opaque);return false;}

struct SeenPairs {bool pair[bodies][bodies]{};uint32_t count{};};
bool pair_observe(void *opaque,const p::BackendOverlap2D &pair){
    auto &seen=*static_cast<SeenPairs *>(opaque);
    if(pair.a>=bodies||pair.b>=bodies||pair.a==pair.b){check(false,"native sensor pair bounds");return false;}
    const auto a=pair.a<pair.b?pair.a:pair.b,b=pair.a<pair.b?pair.b:pair.a;
    check(!seen.pair[a][b],"native pair emitted once");
    seen.pair[a][b]=true;++seen.count;return true;
}
b2ShapeProxy target_proxy(const NativeTarget &t){
    return t.is_circle?b2MakeProxy(&t.circle.center,1,t.circle.radius):b2MakeProxy(t.box.vertices,t.box.count,t.box.radius);
}
void sensor_differential(void *opaque,p::Backend2D backend,const d::Context &context,NativeTarget *targets,uint32_t &seed){
    constexpr uint32_t rounds=64;uint32_t pairs=0,double_sensor=0,candidate_pairs=0;
    for(uint32_t tick=0;tick<rounds;++tick){
        // Reposition a mixed native scene, allowing the actual solver and
        // dynamic sensors to advance. The oracle reads committed poses.
        for(uint32_t i=0;i<bodies;++i){
            const p::BodyState2D state{{{uniform(seed,-7,7),uniform(seed,-7,7)},uniform(seed,-3,3)},{}};
            check(backend.write(opaque,i,state,p::physics2d_write_position|p::physics2d_write_rotation|p::physics2d_write_velocity),"native authored sensor motion");
        }
        check(backend.step(opaque,1.f/60.f),"native sensor differential step");
        for(uint32_t i=0;i<bodies;++i)targets[i].transform=b2Body_GetTransform(context.bodies[i]);
        SeenPairs seen{};
        check(backend.overlaps(opaque,pair_observe,&seen),"actual native sensor snapshot");
        uint32_t expected_count=0;
        for(uint32_t a=0;a<bodies;++a)for(uint32_t b=a+1;b<bodies;++b){
            const auto &x=targets[a],&y=targets[b];bool expected=false;
            if((x.sensor||y.sensor)&&(x.filter.categoryBits&y.filter.maskBits)&&(x.filter.maskBits&y.filter.categoryBits)){
                ++candidate_pairs;
                const b2DistanceInput input{target_proxy(x),target_proxy(y),x.transform,y.transform,true};
                b2SimplexCache cache{};
                // Pinned SDK src/sensor.c uses this threshold rather than
                // the separate fixed-pose volume-query slop.
                expected=b2ShapeDistance(&input,&cache,nullptr,0).distance<10.f*FLT_EPSILON;
            }
            if(expected!=seen.pair[a][b]){
                fprintf(stderr,"sensor oracle tick=%u a=%u b=%u expected=%u actual=%u\n",tick,a,b,unsigned(expected),unsigned(seen.pair[a][b]));exit(1);
            }
            if(expected){++expected_count;if(x.sensor&&y.sensor)++double_sensor;}
        }
        check(seen.count==expected_count,"actual raw count independently verified");pairs+=seen.count;
    }
    check(pairs&&double_sensor&&candidate_pairs>1000,"sensor differential real pairs and same-kind overlaps");
    printf("Box2D3 sensor oracle: %u final-pose snapshots, %u pair candidates, %u actual pairs (%u sensor/sensor) PASS\n",
        rounds,candidate_pairs,pairs,double_sensor);
}
void differential(){
    auto cfg=config2_v3(bodies);
    cfg.gravity={};cfg.max_query_hits=bodies;
    const auto backend=p::box2d3_backend();auto *opaque=backend.create(cfg);check(opaque,"native query world");
    auto &context=*static_cast<d::Context *>(opaque);
    uint32_t seed=0x9b2d8e17u;NativeTarget targets[bodies]{};
    for(uint32_t i=0;i<bodies;++i){
        const auto motion=i%7==0?p::Motion::dynamic_body:i%9==0?p::Motion::kinematic_body:p::Motion::static_body;
        const auto b=body(motion,1u<<(i%3),i%4?7u:3u);
        const p::BodyState2D state{{{float(i%10)*3-14,float(i/10)*3-14},uniform(seed,-3,3)},{}};
        const auto shape=i%2?rectangle({.35f,.7f}):circle(.45f);
        check(backend.add(opaque,i,b,shape,state,i%5==0),"actual native mixed shape");
    }
    check(backend.step(opaque,1.f/60.f),"committed native poses");
    for(uint32_t i=0;i<bodies;++i){
        b2ShapeId shape{};check(b2Body_GetShapes(context.bodies[i],&shape,1)==1,"actual native primitive");
        auto &t=targets[i];t.transform=b2Body_GetTransform(context.bodies[i]);t.filter=b2Shape_GetFilter(shape);
        t.is_circle=b2Shape_GetType(shape)==b2_circleShape;t.sensor=b2Shape_IsSensor(shape);
        if(t.is_circle)t.circle=b2Shape_GetCircle(shape);else t.box=b2Shape_GetPolygon(shape);
    }
    const p::Polygon2D triangle{3,{{-.4f,-.2f},{.8f,-.2f},{-.4f,.7f}}};
    uint32_t hits=0,misses=0,volume_hits=0,mode_casts[3]{},mode_volumes[3]{};
    for(uint32_t i=0;i<queries;++i){
        p::Sweep2D q{};q.from={uniform(seed,-21,21),uniform(seed,-21,21)};
        q.to={uniform(seed,-21,21),uniform(seed,-21,21)};q.angle=uniform(seed,-3,3);
        q.group=1u<<(i%3);q.mask=i%4?7u:3u;q.sensors=p::SensorRayMode((i/3)%3);
        if(i%3==0)q.shape=circle(uniform(seed,.05f,1.f));
        else if(i%3==1)q.shape=rectangle({uniform(seed,.05f,.9f),uniform(seed,.05f,.9f)});
        else {q.shape={p::Shape2D::polygon,{}};q.polygon=&triangle;}
        const uint32_t ignore=i%5?UINT32_MAX:i%bodies;
        const auto source=source_proxy(q.shape,q.polygon,{q.from,q.angle});
        const auto expected=full_cast(targets,source,{q.to.x-q.from.x,q.to.y-q.from.y},q.group,q.mask,ignore,q.sensors);
        p::BackendHit2D actual{};
        check(backend.sweep(opaque,q,ignore,&actual),"native shape cast");
        if(actual.hit!=expected.hit||(actual.hit&&(actual.slot!=expected.slot||fabsf(actual.fraction-expected.fraction)>.0001f||
             hypotf(actual.position.x-expected.position.x,actual.position.y-expected.position.y)>.005f||
             hypotf(actual.normal.x-expected.normal.x,actual.normal.y-expected.normal.y)>.02f))){
            fprintf(stderr,"shape cast mismatch i=%u actual %d/%u %.8f expected %d/%u %.8f\n",i,int(actual.hit),actual.slot,double(actual.fraction),int(expected.hit),expected.slot,double(expected.fraction));exit(1);
        }
        if(actual.hit){++hits;++mode_casts[uint32_t(q.sensors)];}else ++misses;
        // Every second query deliberately targets a real shape's center.
        if(i%2==0){const auto t=targets[i%bodies].transform.p;q.from={t.x+uniform(seed,-1,1),t.y+uniform(seed,-1,1)};}
        const p::OverlapQuery2D v{q.shape,{q.from,q.angle},q.group,q.mask,q.sensors,q.polygon};
        const auto volume=source_proxy(v.shape,v.polygon,v.pose);
        bool expected_set[bodies]{};full_volume(targets,volume,v.group,v.mask,ignore,v.sensors,expected_set);
        Seen seen{};
        check(backend.query_overlap(opaque,v,ignore,collect,&seen)&&seen.valid,"actual native volume query");
        for(uint32_t j=0;j<bodies;++j)if(seen.hits[j]!=expected_set[j]){
            fprintf(stderr,"volume mismatch query=%u slot=%u actual=%d expected=%d\n",i,j,int(seen.hits[j]),int(expected_set[j]));exit(1);
        }
        volume_hits+=seen.count;mode_volumes[uint32_t(v.sensors)]+=seen.count;
    }
    const p::OverlapQuery2D broad{rectangle({32,32}),{{},0},7,7};
    uint32_t visits=0;
    check(backend.query_overlap(opaque,broad,UINT32_MAX,one,&visits)&&visits==1,"global stop across three native body-type trees");
    check(hits>100&&misses>100&&volume_hits>100,"differential exercises hits and misses");
    for(uint32_t i=0;i<3;++i)check(mode_casts[i]&&mode_volumes[i],"all sensor query modes exercise hits");
    printf("Box2D3 differential: %u casts (%u hits, %u misses), %u volumes (%u roots), global visitor stop PASS\n",
        queries,hits,misses,queries,volume_hits);
    printf("Sensor query modes exclude/include/only: casts %u/%u/%u, volumes %u/%u/%u\n",
        mode_casts[0],mode_casts[1],mode_casts[2],mode_volumes[0],mode_volumes[1],mode_volumes[2]);
    sensor_differential(opaque,backend,context,targets,seed);
    backend.destroy(opaque);
}
}
int main(){differential();}
