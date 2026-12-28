#include "veingine/particles/system.hpp"
#include "veingine/particles/schema.hpp"
#include "veingine/schema/registry.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
namespace p=veingine::particles;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace sc=veingine::schema;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"particles:%d %s\n",__LINE__,#x);exit(1);}}while(0)
struct Fixture {e::EcsWorld *world;s::SceneComponents scene;p::Components ids;s::Hierarchy *hierarchy;p::System *system;};
p::Emitter authored(uint64_t period,uint64_t life,uint64_t seed){
    return {period,life,seed,{-1,1,-1},{1,2,1},{0,-.8f,0},
        {.2f,.3f,0,.4f,.1f,{0,0,1,1},{.8f,.3f,.1f,.9f},.1f,.4f},true};
}
Fixture make(uint32_t capacity,uint32_t emitters,uint64_t step){
    Fixture f{};f.world=e::ecs_create({capacity+emitters+4,s::scene_component_count+p::component_count,8});
    CHECK(f.world&&s::scene_register(f.world,&f.scene)==e::ECS_OK&&p::register_components(f.world,f.scene,&f.ids)==e::ECS_OK);
    f.hierarchy=s::hierarchy_create(emitters+4);CHECK(f.hierarchy);
    f.system=p::create(f.world,f.scene,f.ids,{emitters,capacity,step});CHECK(f.system);
    return f;
}
e::EcsEntity emitter(Fixture &f,const p::Emitter &params,s::Vec3 origin={}){
    s::Transform transform{};transform.translation=origin;
    const e::EcsComponent ids[]{f.scene.local,f.ids.emitter};const void *values[]{&transform,&params};
    e::EcsEntity out{};CHECK(e::ecs_spawn_many_values(f.world,{ids,2},values,1,&out)==e::ECS_OK);
    CHECK(e::ecs_has(f.world,out,f.ids.state)&&e::ecs_has(f.world,out,f.scene.global));
    CHECK(s::hierarchy_update(f.hierarchy,f.world,f.scene)==s::HIERARCHY_OK);
    return out;
}
p::EmitterState state(Fixture &f,e::EcsEntity h){auto *v=static_cast<const p::EmitterState*>(e::ecs_get_const(f.world,h,f.ids.state));CHECK(v);return *v;}
void close(Fixture &f){p::destroy(f.system);s::hierarchy_destroy(f.hierarchy);e::ecs_destroy(f.world);f={};}
uint64_t mix(uint64_t digest,const void *ptr,size_t bytes){auto *p=static_cast<const uint8_t*>(ptr);for(size_t i=0;i<bytes;++i)digest=(digest^p[i])*1099511628211ull;return digest;}
uint64_t digest(Fixture &f){
    const e::EcsComponent ids[]{f.ids.motion,f.ids.lifetime,f.ids.visual};e::EcsQuery q{};e::EcsBatch b{};
    CHECK(e::ecs_query_begin(f.world,{ids,3},{},&q)==e::ECS_OK);uint64_t sum=14695981039346656037ull;
    e::EcsStatus status;
    while((status=e::ecs_query_next(&q,&b))==e::ECS_OK){
        size_t stride{};const auto *m=e::ecs_batch_column_const(&b,f.ids.motion,&stride);CHECK(m&&stride==sizeof(p::Motion));sum=mix(sum,m,stride*b.count);
        const auto *l=e::ecs_batch_column_const(&b,f.ids.lifetime,&stride);CHECK(l&&stride==sizeof(p::Lifetime));sum=mix(sum,l,stride*b.count);
        const auto *v=e::ecs_batch_column_const(&b,f.ids.visual,&stride);CHECK(v&&stride==sizeof(p::Visual));sum=mix(sum,v,stride*b.count);
    }
    CHECK(status==e::ECS_END);return sum;
}
void schema_test(){
    const auto &schema=p::emitter_schema();auto value=authored(10000000,50000000,42);CHECK(sc::schema_valid(schema)&&sc::schema_default_valid(schema)&&sc::schema_value_valid(schema,&value));
    size_t bytes{};CHECK(sc::schema_wire_size(schema,&bytes)&&bytes);
    auto *wire=malloc(bytes),*again=malloc(bytes);CHECK(wire&&again);
    p::Emitter restored{};CHECK(sc::schema_wire_encode(schema,&value,wire,bytes)&&sc::schema_wire_decode(schema,wire,bytes,&restored)&&
        sc::schema_value_valid(schema,&restored)&&sc::schema_wire_encode(schema,&restored,again,bytes)&&!memcmp(wire,again,bytes));
    value.interval_ns=0;CHECK(!sc::schema_value_valid(schema,&value));
    auto f=make(8,2,10000000);const sc::ComponentBinding binding{&schema,f.ids.emitter};
    auto *reg=sc::registry_bind(f.world,&binding,1,1024);CHECK(reg&&sc::registry_find_component(reg,f.ids.emitter));sc::registry_destroy(reg);
    close(f);free(wire);free(again);
}
void replay(){
    constexpr uint64_t step=10000000;
    auto a=make(32,2,step),b=make(32,2,step);
    const auto params=authored(2*step,5*step,19);const auto ea=emitter(a,params,{1,2,3}),eb=emitter(b,params,{1,2,3});
    CHECK(p::tick(a.system)==e::ECS_OK&&p::tick(b.system)==e::ECS_OK&&!p::stats(a.system).spawned);
    CHECK(p::tick(a.system)==e::ECS_OK&&p::tick(b.system)==e::ECS_OK&&p::stats(a.system).live==1);
    CHECK(state(a,ea).sequence==1&&state(a,ea).phase_ns==0);
    for(uint32_t i=0;i<100;++i){
        CHECK(p::tick(a.system)==e::ECS_OK&&p::tick(b.system)==e::ECS_OK&&digest(a)==digest(b));
        CHECK(state(a,ea).sequence==state(b,eb).sequence);
    }
    const auto before=p::stats(a.system).live;CHECK(e::ecs_despawn(a.world,ea)==e::ECS_OK);
    for(uint32_t i=0;i<5;++i)CHECK(p::tick(a.system)==e::ECS_OK&&!p::stats(a.system).spawned);
    CHECK(before>0&&!p::stats(a.system).live);
    close(a);close(b);
}
void capacity_and_phase(){
    auto f=make(3,3,10);auto params=authored(1,10,7);auto a=emitter(f,params),b=emitter(f,params,{4,0,0});
    CHECK(p::tick(f.system)==e::ECS_OK);auto st=p::stats(f.system);CHECK(st.live==3&&st.spawned==3&&st.dropped==17);
    CHECK(state(f,a).sequence==10&&state(f,b).sequence==10);
    const e::EcsComponent mid=f.ids.motion;e::EcsQuery query{};e::EcsBatch batch{};
    CHECK(e::ecs_query_begin(f.world,{&mid,1},{},&query)==e::ECS_OK&&e::ecs_query_next(&query,&batch)==e::ECS_OK&&batch.count==3);
    size_t stride{};const auto *motion=static_cast<const p::Motion*>(e::ecs_batch_column_const(&batch,mid,&stride));
    CHECK(motion&&stride==sizeof(p::Motion));for(uint32_t i=0;i<batch.count;++i)CHECK(motion[i].position.x==0);
    // Capacity is assigned by stable emitter index, not table traversal.
    CHECK(e::ecs_despawn(f.world,a)==e::ECS_OK);
    CHECK(p::tick(f.system)==e::ECS_OK);st=p::stats(f.system);CHECK(st.expired==3&&st.live==3&&st.dropped==7&&state(f,b).sequence==20);
    params.enabled=false;CHECK(e::ecs_set(f.world,b,f.ids.emitter,&params)==e::ECS_OK);
    CHECK(p::tick(f.system)==e::ECS_OK&&!p::stats(f.system).live&&state(f,b).sequence==20);
    params.enabled=true;params.interval_ns=UINT64_MAX;params.lifetime_ns=100;
    const p::EmitterState phase{UINT64_MAX-5,UINT64_MAX};CHECK(e::ecs_set(f.world,b,f.ids.emitter,&params)==e::ECS_OK&&e::ecs_set(f.world,b,f.ids.state,&phase)==e::ECS_OK);
    CHECK(p::tick(f.system)==e::ECS_OK&&state(f,b).phase_ns==5&&state(f,b).sequence==0&&p::stats(f.system).spawned==1);
    close(f);
}
void invalid_and_lock(){
    auto f=make(4,2,10);auto params=authored(10,100,1);auto h=emitter(f,params);
    CHECK(p::tick(f.system)==e::ECS_OK);auto before=digest(f);params.interval_ns=0;
    CHECK(e::ecs_set(f.world,h,f.ids.emitter,&params)==e::ECS_OK&&p::tick(f.system)==e::ECS_INVALID&&digest(f)==before);
    params.enabled=false;CHECK(e::ecs_set(f.world,h,f.ids.emitter,&params)==e::ECS_OK);
    CHECK(e::ecs_lock_structure(f.world)&&p::tick(f.system)==e::ECS_LIMIT&&digest(f)==before);e::ecs_unlock_structure(f.world);
    const e::EcsComponent motion_id=f.ids.motion;e::EcsQuery q{};e::EcsBatch batch{};
    CHECK(e::ecs_query_begin(f.world,{&motion_id,1},{},&q)==e::ECS_OK&&e::ecs_query_next(&q,&batch)==e::ECS_OK&&batch.count==1);
    size_t stride{};auto *m=static_cast<p::Motion*>(e::ecs_batch_column(&batch,motion_id,&stride));CHECK(m&&stride==sizeof(*m));m->position.x=NAN;
    CHECK(p::tick(f.system)==e::ECS_OK&&p::stats(f.system).invalid==1&&!p::stats(f.system).live);
    close(f);
}
uint64_t ns(){timespec ts{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&ts));return uint64_t(ts.tv_sec)*1000000000+uint64_t(ts.tv_nsec);}
int cmp(const void *p,const void *q){double a=*static_cast<const double*>(p),b=*static_cast<const double*>(q);return (a>b)-(a<b);}
void benchmark(uint32_t count){
    constexpr uint64_t step=1000000;auto f=make(count,1,step);auto params=authored(1,UINT64_C(60000000000),7);
    auto h=emitter(f,params);const auto before=ns();CHECK(p::tick(f.system)==e::ECS_OK&&p::stats(f.system).live==count);
    const auto spawn_ms=(ns()-before)/1e6;
    params.enabled=false;CHECK(e::ecs_set(f.world,h,f.ids.emitter,&params)==e::ECS_OK);
    const auto bytes=e::ecs_stats(f.world).allocated_bytes;double times[50]{};
    for(uint32_t i=0;i<60;++i){const auto start=ns();CHECK(p::tick(f.system)==e::ECS_OK&&p::stats(f.system).live==count);if(i>=10)times[i-10]=(ns()-start)/1e6;}
    CHECK(e::ecs_stats(f.world).allocated_bytes==bytes);qsort(times,50,sizeof(double),cmp);
    printf("Actual ECS particles n=%u spawn_ms=%.3f tick_p50_ms=%.3f p95_ms=%.3f world_bytes=%zu scratch_bytes=%zu digest=%016llx\n",
           count,spawn_ms,times[25],times[47],bytes,p::stats(f.system).scratch_bytes,(unsigned long long)digest(f));
    close(f);
}
int main(){schema_test();replay();capacity_and_phase();invalid_and_lock();benchmark(10000);benchmark(100000);
    puts("ECS particle fixed tick, schema, stable capacity/sequence, emitter removal, invalid retirement and dense scale PASS");}
