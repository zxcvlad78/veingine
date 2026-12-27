#include "projection_fixture.h"
#include "native_test_support.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/loop/core.hpp"
#include <math.h>
#include "veingine/threading/thread.hpp"
#include <string.h>
#include <time.h>

namespace d=veingine::ecsdb;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace sch=veingine::schedule;
namespace loop=veingine::loop;
namespace {
using d::test::check;
struct Rich{
    uint64_t exact;uint32_t value;float f;char label[32];bool flag;
    int64_t signed64;double g;int32_t signed32;uint32_t hidden;
};
constexpr Rich initial{UINT64_MAX,0,1.25f,"forge",true,INT64_MIN,2.5,-123,777};
constexpr s::Property rich_fields[]{
    {"exact","Exact",s::PropertyType::u64,offsetof(Rich,exact),0},
    {"value","Value",s::PropertyType::u32,offsetof(Rich,value),0},
    {"f","F",s::PropertyType::f32,offsetof(Rich,f),0},
    {"label","Label",s::PropertyType::text,offsetof(Rich,label),sizeof(initial.label)},
    {"flag","Flag",s::PropertyType::boolean,offsetof(Rich,flag),0},
    {"signed64","Signed64",s::PropertyType::i64,offsetof(Rich,signed64),0},
    {"g","G",s::PropertyType::f64,offsetof(Rich,g),0},
    {"signed32","Signed32",s::PropertyType::i32,offsetof(Rich,signed32),0}};
constexpr s::Schema rich{"rich","Rich",rich_fields,&initial,{sizeof(Rich),alignof(Rich),e::ECS_ARCHETYPE},8,false};
constexpr uint32_t zero=0;
constexpr s::Property mark_fields[]{{"value","Value",s::PropertyType::u32,0,0}};
constexpr s::Schema mark{"mark","Mark",mark_fields,&zero,{4,4,e::ECS_SPARSE},1,false};
constexpr s::Schema tag{"tag","Tag",nullptr,nullptr,{0,1,e::ECS_SPARSE},0,false};
constexpr s::Schema dense_mark{"mark","Mark",mark_fields,&zero,{4,4,e::ECS_ARCHETYPE},1,false};
constexpr s::Schema dense_tag{"tag","Tag",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
constexpr s::Schema blocked{"blocked","Blocked",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
struct World{
    e::EcsWorld *ecs{};d::Database *db{};e::EcsComponent rich{},mark{},tag{},blocked{},extra{},score{};
    ProjectionExpected *expected{};uint32_t limit{},matches{};uint64_t sum{};
};
World create(uint32_t limit,bool dense=false){
    const auto &mark_schema=dense?dense_mark:mark;const auto &tag_schema=dense?dense_tag:tag;
    World w{};w.limit=limit;w.ecs=e::ecs_create({limit,16,16});
    check(w.ecs&&e::ecs_register(w.ecs,rich.storage,&w.rich)==e::ECS_OK&&
          e::ecs_register(w.ecs,tag_schema.storage,&w.tag)==e::ECS_OK&&
          e::ecs_register(w.ecs,mark_schema.storage,&w.mark)==e::ECS_OK&&
          e::ecs_register(w.ecs,blocked.storage,&w.blocked)==e::ECS_OK&&
          e::ecs_register(w.ecs,{0,1,e::ECS_ARCHETYPE},&w.extra)==e::ECS_OK&&
          e::ecs_register(w.ecs,d::test::score.storage,&w.score)==e::ECS_OK&&
          e::ecs_require(w.ecs,w.rich,w.tag)==e::ECS_OK,"V3 actual registry and required tag");
    const d::Binding bindings[]{{&rich,w.rich},{&tag_schema,w.tag},{&mark_schema,w.mark},{&blocked,w.blocked},{&d::test::score,w.score}};
    w.db=d::database_create(w.ecs,bindings,5,4096);check(w.db,"V3 database");
    w.expected=static_cast<ProjectionExpected *>(calloc(limit,sizeof(ProjectionExpected)));check(w.expected,"test expectations");
    return w;
}
void destroy(World &w){free(w.expected);d::database_destroy(w.db);e::ecs_destroy(w.ecs);}
e::EcsEntity spawn(World &w,uint32_t value,bool has_rich=true,bool has_mark=true,bool is_blocked=false,bool extra=false){
    e::EcsComponent types[4]{};uint32_t count=0;if(has_rich)types[count++]=w.rich;if(has_mark)types[count++]=w.mark;
    if(is_blocked)types[count++]=w.blocked;
    if(extra)types[count++]=w.extra;
    e::EcsEntity entity{};check(e::ecs_spawn(w.ecs,{types,count},&entity)==e::ECS_OK,"V3 spawn");
    Rich v=initial;v.value=value;const uint32_t m=2*value+1;
    if(has_rich)check(e::ecs_set(w.ecs,entity,w.rich,&v)==e::ECS_OK,"V3 populate rich");
    if(has_mark)check(e::ecs_set(w.ecs,entity,w.mark,&m)==e::ECS_OK,"V3 populate mark");
    const bool match=has_rich&&has_mark&&!is_blocked;
    w.expected[entity.index]={entity.generation,value,m,match?1u:0u,0};
    if(match){++w.matches;w.sum+=uint64_t(value)+m;}
    return entity;
}
ProjectionProbe probe(World &w,uint32_t capacity){
    ProjectionProbe p{};p.expected=w.expected;p.entity_limit=w.limit;p.expected_count=w.matches;p.capacity=capacity;return p;
}
void run(d::NativeSession *s,ProjectionProbe &p,uint32_t mode){
    p.mode=mode;const auto status=d::native_session_tick(s,1);
    if(status!=VNG_OK)fprintf(stderr,"V3 mode %u visited %u batches %u: %s\n",mode,p.visited,p.batches,d::native_session_error(s));
    check(status==VNG_OK,"actual V3 callback");
}
void selected_codec(World &w){
    const auto *entry=s::registry_find(w.db,"rich");const auto *validated=s::registry_find(w.db,"score");
    check(entry&&validated,"borrowed schema entries");
    const uint32_t f[]{0,3};size_t bytes{};
    check(s::registry_wire_selected_size(*entry,f,2,&bytes)&&bytes==40,"canonical selected exact+text bytes");
    Rich broken=initial;memset(broken.label,'a',sizeof(broken.label));
    uint8_t out[40];memset(out,0xa5,sizeof(out));
    check(!s::registry_wire_selected_encode(*entry,f,2,&broken,out,sizeof(out)),"selected invalid text rejected");
    for(uint8_t b:out)check(b==0xa5,"invalid selected encoding changes no bytes");
    broken=initial;broken.f=NAN;
    check(s::registry_wire_selected_encode(*entry,f,2,&broken,out,sizeof(out)),"unselected field not read without domain validator");
    const d::test::Score invalid{101,0};
    const uint32_t field[]{0};uint32_t sentinel=0xdeadbeef;
    check(!s::registry_wire_selected_encode(*validated,field,1,&invalid,&sentinel,4)&&sentinel==0xdeadbeef,
        "custom native invariant honored before selected encode");
    const uint32_t unordered[]{3,0};size_t unchanged=99;
    check(!s::registry_wire_selected_size(*entry,unordered,2,&unchanged)&&unchanged==99,"bad schema projection size leaves output unchanged");
}
struct Foreign{const vng_ecsdb_api_v1 *api{};vng_status status{};};
void *foreign(void *opaque){
    auto &f=*static_cast<Foreign *>(opaque);const auto *v3=vng_ecsdb_api_as_v3(f.api);
    f.status=v3->query_projected(f.api->context,nullptr,nullptr,nullptr);return nullptr;
}
void correctness(const char *plugin){
    auto w=create(32);auto first=spawn(w,5);spawn(w,8,true,true,false,true);spawn(w,13);spawn(w,90,true,true,true);
    spawn(w,19,true,false);spawn(w,25,false,true);spawn(w,99,false,false);
    selected_codec(w);
    auto p=probe(w,2);auto m=projection_fixture_module();
    d::NativeSession *session{};
    check(d::native_session_open(w.db,m,VNG_ECSDB_READ|VNG_ECSDB_PROJECT,&p,&session)==VNG_INVALID&&!session&&!p.attached,
          "project requires READ+QUERY");
    check(d::native_session_open(w.db,m,VNG_ECSDB_READ|VNG_ECSDB_QUERY,&p,&session)==VNG_INVALID&&!session&&!p.attached,
          "required PROJECT missing");
    auto v2=m;v2.version=VNG_ECSDB_ABI_V2;v2.required_capabilities=VNG_ECSDB_READ|VNG_ECSDB_QUERY;
    check(d::native_session_open(w.db,v2,VNG_ECSDB_CAPS_V3,&p,&session)==VNG_INVALID&&!session&&!p.attached,"old ABI refuses V3 grant");
    auto optional=m;optional.required_capabilities=VNG_ECSDB_READ|VNG_ECSDB_QUERY;p.mode=PROJECT_NO_GRANT;
    check(d::native_session_open(w.db,optional,VNG_ECSDB_READ|VNG_ECSDB_QUERY,&p,&session)==VNG_OK,"V3 optional grant");
    run(session,p,PROJECT_NO_GRANT);check(d::native_session_close(session)==VNG_OK,"optional grant cleanup");
    p=probe(w,2);
    check(d::native_session_open(w.db,m,VNG_ECSDB_CAPS_V3,&p,&session)==VNG_OK,"actual V3 C11 module");
    auto *schedule=sch::schedule_create(w.ecs,nullptr,{1,4,0});sch::SystemId id{};
    check(schedule&&sch::schedule_add(schedule,{sch::Phase::Fixed,d::test::fixed,session,nullptr,0,false,0},&id)==sch::SCHEDULE_OK&&
          sch::schedule_compile(schedule)==sch::SCHEDULE_OK,"exclusive V3 fixed registration");
    loop::LoopState ls{};check(loop::loop_init(&ls,{16666667,16666667,1,0},0)==loop::LOOP_OK&&
        loop::loop_frame(&ls,16666667,sch::schedule_callbacks(schedule))==loop::LOOP_OK&&p.visited==w.matches&&p.sum==w.sum&&
        p.batches==2&&p.guards==2,"real fixed projected read, batch across distinct archetypes/sparse");
    sch::schedule_destroy(schedule);
    constexpr uint32_t modes[]{PROJECT_FULL,PROJECT_IDENTITIES,PROJECT_PREFIX,PROJECT_COPY_INPUTS,PROJECT_SELECTED};
    for(uint32_t mode:modes){run(session,p,mode);check(p.visited==w.matches&&p.sum==w.sum&&p.batches==2,"exact V3 rows");}
    run(session,p,PROJECT_BAD);check(!p.visited&&!p.batches,"preflight calls no visitor");
    run(session,p,PROJECT_STOP);check(p.visited==2&&p.batches==1,"early stop");
    run(session,p,PROJECT_FAIL);check(p.visited==2&&p.batches==1,"visitor failure propagated");
    check(e::ecs_lock_read(w.ecs),"exclusive read phase released");e::ecs_unlock_read(w.ecs);
    auto broken=initial;broken.value=5;broken.f=NAN;
    check(e::ecs_set(w.ecs,first,w.rich,&broken)==e::ECS_OK,"invalid unselected native field");
    p.capacity=8;run(session,p,PROJECT_SELECTED_INVALID);check(p.visited==w.matches,"selected fields independent for noncustom schema");
    run(session,p,PROJECT_FULL_INVALID);check(!p.batches,"failed full encode not delivered");
    broken.f=1.25f;check(e::ecs_set(w.ecs,first,w.rich,&broken)==e::ECS_OK,"repair native field");
    const auto old=first;check(e::ecs_despawn(w.ecs,old)==e::ECS_OK,"retire native id");
    w.sum-=uint64_t(w.expected[old.index].value)+w.expected[old.index].mark;--w.matches;
    first=spawn(w,21);check(first.index==old.index&&first.generation!=old.generation,"generation reuse");
    p.capacity=2;run(session,p,PROJECT_SELECTED);check(p.visited==w.matches&&p.sum==w.sum,"reused identity exact");
    Foreign f{p.api};veingine::threading::Thread thread{};
    check(!veingine::threading::thread_start(&thread, foreign, &f)&&!veingine::threading::thread_join(&thread)&&f.status==VNG_BAD_STATE,"foreign owner refusal");
    check(d::native_session_close(session)==VNG_OK&&p.detached==1,"V3 static close");
    p=probe(w,2);ProjectionProbe *configuration=&p;
    check(d::native_session_open_library(w.db,plugin,VNG_ECSDB_CAPS_V3,&configuration,sizeof(configuration),&session)==VNG_OK&&
          p.created==1&&p.attached==1,"actual separately loaded C11 V3 DSO");
    run(session,p,PROJECT_SELECTED);check(p.visited==w.matches&&p.sum==w.sum,"V3 DSO actual query");
    check(d::native_session_close(session)==VNG_OK&&p.detached==1&&p.destroyed==1,"DSO cleanup");
    destroy(w);
}
constexpr uint32_t wide_count=70;
struct WideProbe{uint32_t visits{};};
vng_status wide_attach(void *,const vng_ecsdb_api_v1 *api){return vng_ecsdb_api_as_v3(api)?VNG_OK:VNG_INVALID;}
void wide_detach(void *,const vng_ecsdb_api_v1 *){}
vng_status wide_visit(void *user,const vng_entity *entities,const void *wire,uint32_t count,uint64_t row){
    auto &p=*static_cast<WideProbe *>(user);
    if(!entities||count!=1||wire||row||!entities[0].generation)return VNG_INVALID;
    ++p.visits;return VNG_OK;
}
vng_status wide_tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t){
    const auto *v3=vng_ecsdb_api_as_v3(api);uint32_t required[wide_count]{};
    vng_query_projection_v3 projections[wide_count]{};
    for(uint32_t i=0;i<wide_count;++i){required[i]=wide_count-1-i;projections[i].component=i;}
    vng_entity ent[2]{};const vng_query_v3 q{required,wide_count,nullptr,0,projections,wide_count,2,ent,nullptr,0};
    return v3->query_projected(api->context,&q,wide_visit,user);
}
void wide_projection(){
    auto *w=e::ecs_create({4,wide_count,4});check(w,"wide V3 ECS");
    char keys[wide_count][16]{};s::Schema schemas[wide_count]{};d::Binding bindings[wide_count]{};e::EcsComponent ids[wide_count]{};
    for(uint32_t i=0;i<wide_count;++i){
        snprintf(keys[i],sizeof(keys[i]),"tag_%03u",wide_count-1-i);
        schemas[i]={keys[i],keys[i],nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
        check(e::ecs_register(w,schemas[i].storage,ids+i)==e::ECS_OK,"wide V3 register");bindings[i]={schemas+i,ids[i]};
    }
    auto *db=d::database_create(w,bindings,wide_count,4096);check(db,"wide V3 registry");
    e::EcsEntity all{},partial{};
    check(e::ecs_spawn(w,{ids,wide_count},&all)==e::ECS_OK&&e::ecs_spawn(w,{ids,wide_count-1},&partial)==e::ECS_OK,
          "wide V3 actual compositions");
    const vng_native_module_v1 m{VNG_ECSDB_ABI_V3,sizeof(m),VNG_ECSDB_READ|VNG_ECSDB_QUERY|VNG_ECSDB_PROJECT,wide_attach,wide_tick,wide_detach};
    WideProbe p{};d::NativeSession *s{};
    check(d::native_session_open(db,m,VNG_ECSDB_READ|VNG_ECSDB_QUERY|VNG_ECSDB_PROJECT,&p,&s)==VNG_OK&&
          d::native_session_tick(s,1)==VNG_OK&&p.visits==1&&d::native_session_close(s)==VNG_OK,
          "70 projected zero-byte tags and unsorted required filters");
    d::database_destroy(db);e::ecs_destroy(w);
}
double now(){timespec t{};check(!clock_gettime(CLOCK_MONOTONIC,&t),"clock");return double(t.tv_sec)*1e3+t.tv_nsec/1e6;}
int compare(const void *p,const void *q){const auto a=*static_cast<const double *>(p),b=*static_cast<const double *>(q);return (a>b)-(a<b);}
void benchmark(bool dense){
    constexpr uint32_t count=100000,runs=30;
    auto w=create(count,dense);
    for(uint32_t i=0;i<count;++i)spawn(w,i%101,true,true,false,i>=count/2);
    auto p=probe(w,128);auto m=projection_fixture_module();d::NativeSession *s{};
    check(d::native_session_open(w.db,m,VNG_ECSDB_READ|VNG_ECSDB_QUERY|VNG_ECSDB_PROJECT,&p,&s)==VNG_OK,"benchmark V3");
    const auto bytes=e::ecs_stats(w.ecs).allocated_bytes;
    constexpr uint32_t modes[]{PROJECT_BENCH_FULL,PROJECT_BENCH_SELECTED,PROJECT_BENCH_SELECTED,PROJECT_BENCH_FULL,
        PROJECT_BENCH_SELECTED,PROJECT_BENCH_FULL,PROJECT_BENCH_FULL,PROJECT_BENCH_SELECTED};
    for(uint32_t mode:modes){
        run(s,p,mode);check(p.visited==count&&p.sum==w.sum,"benchmark warm");
        double durations[runs]{};
        for(uint32_t i=0;i<runs;++i){const auto start=now();run(s,p,mode);
            durations[i]=now()-start;check(p.visited==count&&p.sum==w.sum,"native actual 100k multi projection");}
        qsort(durations,runs,sizeof(double),compare);
        printf("V3 100k %s %s: p50 %.6f ms p95 %.6f ms, batches=%u sum=%llu\n",
            dense?"dense":"mixed",mode==PROJECT_BENCH_FULL?"full73":"selected8",(durations[14]+durations[15])*.5,durations[28],
            p.batches,(unsigned long long)p.sum);
    }
    check(e::ecs_stats(w.ecs).allocated_bytes==bytes&&d::native_session_close(s)==VNG_OK,"V3 no ECS allocation growth and close");
    printf("%s ECS allocated %zu B, full wire 9344 B vs selected 1024 B at capacity128, rows exact\n",dense?"dense":"mixed",bytes);
    destroy(w);
}
}
int main(int argc,char **argv){
    check(argc==2||argc==3,"V3 plugin path and optional --scale");
    if(argc==3&&strcmp(argv[2],"--bench-only")==0){benchmark(true);benchmark(false);return 0;}
    correctness(argv[1]);wide_projection();
    if(argc==3&&strcmp(argv[2],"--scale")==0){benchmark(true);benchmark(false);}
    puts("ECSDB V3: multi-component selected fields, canonical rows, bounds, revocation of borrowed columns, C11 static/DSO and real scheduler PASS");
}
