#include "native_query_fixture.h"
#include "native_fixture.h"
#include "native_test_support.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/loop/core.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "veingine/threading/thread.hpp"

namespace d=veingine::ecsdb;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace sch=veingine::schedule;
namespace loop=veingine::loop;
namespace {
using d::test::check;
using d::test::Score;
using d::test::score;
using d::test::tag;
constexpr uint32_t zero=0;
constexpr s::Property mark_fields[]{{"value","Value",s::PropertyType::u32,0,0}};
constexpr s::Schema mark{"mark","Mark",mark_fields,&zero,{4,4,e::ECS_SPARSE},1,false};
constexpr s::Schema blocked{"blocked","Blocked",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
constexpr s::Schema hidden{"hidden","Hidden",nullptr,nullptr,{0,1,e::ECS_SPARSE},0,false};
struct World {e::EcsWorld *ecs{};d::Database *db{};e::EcsComponent native{},score{},tag{},mark{},blocked{},hidden{};uint32_t limit{};};
World create(uint32_t limit){
    World w{};w.limit=limit;w.ecs=e::ecs_create({limit,16,16});
    check(w.ecs&&e::ecs_register(w.ecs,{0,1,e::ECS_ARCHETYPE},&w.native)==e::ECS_OK&&
          e::ecs_register(w.ecs,score.storage,&w.score)==e::ECS_OK&&
          e::ecs_register(w.ecs,hidden.storage,&w.hidden)==e::ECS_OK&&
          e::ecs_register(w.ecs,mark.storage,&w.mark)==e::ECS_OK&&
          e::ecs_register(w.ecs,tag.storage,&w.tag)==e::ECS_OK&&
          e::ecs_register(w.ecs,blocked.storage,&w.blocked)==e::ECS_OK&&
          e::ecs_require(w.ecs,w.score,w.tag)==e::ECS_OK,"query native registry and require");
    const d::Binding bindings[]{{&score,w.score},{&tag,w.tag},{&mark,w.mark},{&blocked,w.blocked},{&hidden,w.hidden}};
    w.db=d::database_create(w.ecs,bindings,5,4096);check(w.db,"query ECSDB registry");
    return w;
}
void destroy(World &w){d::database_destroy(w.db);e::ecs_destroy(w.ecs);}
e::EcsEntity spawn(World &w,bool has_score,bool has_tag,bool has_mark,bool has_blocked,bool has_hidden,uint32_t value){
    e::EcsComponent ids[6]{};uint32_t n=0;
    ids[n++]=w.native;
    if(has_score)ids[n++]=w.score;
    if(has_hidden)ids[n++]=w.hidden;
    if(has_mark)ids[n++]=w.mark;
    if(has_tag)ids[n++]=w.tag;
    if(has_blocked)ids[n++]=w.blocked;
    e::EcsEntity ent{};check(e::ecs_spawn(w.ecs,{ids,n},&ent)==e::ECS_OK,"spawn real composable entity");
    const Score v{value,42};
    if(has_score)check(e::ecs_set(w.ecs,ent,w.score,&v)==e::ECS_OK,"native score");
    if(has_mark)check(e::ecs_set(w.ecs,ent,w.mark,&value)==e::ECS_OK,"native sparse value");
    return ent;
}
void prepare(World &w,QueryProbe &p,uint32_t mode,bool profile=false){
    p.mode=mode;p.profile=profile;p.expected_count=0;p.sum=0;
    memset(p.expected,0,size_t(p.entity_limit)*sizeof(QueryExpected));
    e::EcsQuery query{};e::EcsBatch batch{};e::EcsStatus st{};
    check(e::ecs_query_begin(w.ecs,{},{},&query)==e::ECS_OK,"reference all-entity query");
    while((st=e::ecs_query_next(&query,&batch))==e::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
        auto ent=batch.entities[i];bool match=false;uint32_t val=0;
        const auto *v=static_cast<const Score *>(e::ecs_get_const(w.ecs,ent,w.score));
        if(mode==QUERY_ALL)match=true;
        else if(mode==QUERY_TAG)match=e::ecs_has(w.ecs,ent,w.tag);
        else if(mode==QUERY_SPARSE||mode==QUERY_MIXED_SPARSE){
            const auto *m=static_cast<const uint32_t *>(e::ecs_get_const(w.ecs,ent,w.mark));if(m&&(mode==QUERY_SPARSE||v)){match=true;val=*m;}
        }else{
            match=v&&(profile||(e::ecs_has(w.ecs,ent,w.tag)&&!e::ecs_has(w.ecs,ent,w.blocked)&&!e::ecs_has(w.ecs,ent,w.hidden)));
            if(match&&(mode==QUERY_PROJECT||mode==QUERY_UNBATCHED||mode==QUERY_ENCODE_FAIL))val=v->value;
        }
        if(match){p.expected[ent.index]={ent.generation,val,1,0};++p.expected_count;}
    }
    check(st==e::ECS_END,"reference query complete");
}
void run(World &w,d::NativeSession *session,QueryProbe &p,uint32_t mode){
    prepare(w,p,mode);
    const auto result=d::native_session_tick(session,1);
    if(result!=VNG_OK)fprintf(stderr,"mode=%u visited=%u expected=%u batches=%u err=%s\n",mode,p.visited,p.expected_count,p.batches,d::native_session_error(session));
    check(result==VNG_OK,"query fixture tick");
}
struct QueryWorker {const vng_ecsdb_api_v2 *api{};vng_status result{};};
extern "C" vng_status unused_visit(void *,const vng_entity *,const void *,uint32_t,uint64_t){return VNG_OK;}
void *foreign_thread(void *ptr){
    auto &w=*static_cast<QueryWorker *>(ptr);w.result=w.api->query(w.api->base.context,nullptr,unused_visit,nullptr);return nullptr;
}
void correctness(const char *plugin){
    auto w=create(32);
    auto first=spawn(w,true,false,false,false,false,5);
    spawn(w,true,false,true,false,false,7);
    spawn(w,true,false,true,true,false,9);
    spawn(w,true,false,false,false,true,11);
    spawn(w,true,false,false,false,false,13);
    spawn(w,false,true,true,false,false,15);
    spawn(w,false,false,true,false,false,17);
    spawn(w,false,false,false,false,false,19);
    e::EcsEntity empty{};check(e::ecs_spawn(w.ecs,{},&empty)==e::ECS_OK,"empty archetype entity");
    QueryExpected expected[32]{};
    QueryProbe p{};p.expected=expected;p.entity_limit=32;p.capacity=3;
    auto module=query_fixture_module();
    d::NativeSession *session=nullptr;
    auto old=native_fixture_module();
    check(d::native_session_open(w.db,old,VNG_ECSDB_CAPS_V2,&p,&session)==VNG_INVALID&&!session,
        "V1 cannot acquire V2 grant before callback");
    check(d::native_session_open(w.db,module,VNG_ECSDB_QUERY,&p,&session)==VNG_INVALID&&!session&&!p.attached,
        "query requires READ");
    check(d::native_session_open(w.db,module,VNG_ECSDB_READ,&p,&session)==VNG_INVALID&&!session&&!p.attached,
        "required QUERY missing");
    check(d::native_session_open(w.db,module,VNG_ECSDB_CAPS_V2,&p,&session)==VNG_OK&&p.attached==1,"C11 v2 open");
    check(w.score!=p.score,"native ids differ from sorted registry ids");
    const auto *api=vng_ecsdb_api_as_v2(p.api);check(api,"actual v2 projection table");
    check(api->query(api->base.context,nullptr,unused_visit,nullptr)==VNG_BAD_STATE,"API outside callback");
    QueryWorker worker{api,VNG_OK};veingine::threading::Thread thread{};
    check(veingine::threading::thread_start(&thread, foreign_thread, &worker)==0&&veingine::threading::thread_join(&thread)==0&&worker.result==VNG_BAD_STATE,
        "wrong thread query rejected");
    prepare(w,p,QUERY_PROJECT);
    auto *schedule=veingine::schedule::schedule_create(w.ecs,nullptr,{1,4,0});check(schedule,"native query schedule");
    constexpr uint64_t step_ns=16666667;
    const sch::Access access[]{{w.score,sch::AccessMode::Read},{w.hidden,sch::AccessMode::Read},
        {w.tag,sch::AccessMode::Read},{w.blocked,sch::AccessMode::Read}};
    sch::SystemId id{};
    check(sch::schedule_add(schedule,{sch::Phase::Fixed,d::test::fixed,session,access,4,false,1},&id)==sch::SCHEDULE_OK&&
          sch::schedule_compile(schedule)==sch::SCHEDULE_OK,"exclusive fixed native query system");
    loop::LoopState ls{};
    check(loop::loop_init(&ls,{step_ns,step_ns,1,0},0)==loop::LOOP_OK&&
          loop::loop_frame(&ls,step_ns,sch::schedule_callbacks(schedule))==loop::LOOP_OK&&
          p.visited==3&&p.batches==1&&p.sum==25&&p.guard_checks==1,"required derived tag + dense/sparse exclusions in real fixed loop");
    sch::schedule_destroy(schedule);
    run(w,session,p,QUERY_UNBATCHED);check(p.visited==3&&p.sum==25,"same canonical bytes via base API");
    run(w,session,p,QUERY_TAG);check(p.visited==6&&p.batches==2&&p.sum==0,"tag-only query and zero payload");
    run(w,session,p,QUERY_SPARSE);check(p.visited==4&&p.sum==48,"sparse-only native column projected");
    run(w,session,p,QUERY_MIXED_SPARSE);check(p.visited==2&&p.sum==16,"mixed required sparse projection");
    run(w,session,p,QUERY_ALL);check(p.visited==9&&p.batches>=3,"all-live including native-only composition");
    run(w,session,p,QUERY_BAD_ARGUMENTS);check(!p.visited,"invalid descriptors call no visitor");
    p.capacity=1;run(w,session,p,QUERY_VISITOR_STOP);check(p.visited==1,"explicit early stop");
    run(w,session,p,QUERY_VISITOR_FAIL);check(p.visited==1,"explicit visitor failure");
    p.capacity=3;check(e::ecs_entity_count(w.ecs)==9,"read-only no mutation");
    auto saved=p.saved;
    // Another session uses the same actual world but cannot use the first
    // session's handles. Dynamic C plugin uses the unchanged descriptor ABI.
    QueryExpected second_expected[32]{};QueryProbe second{};second.expected=second_expected;second.entity_limit=32;second.capacity=2;
    second.foreign=saved;
    d::NativeSession *other=nullptr;QueryProbe *configuration=&second;
    check(d::native_session_open_library(w.db,plugin,VNG_ECSDB_CAPS_V2,&configuration,sizeof(configuration),&other)==VNG_OK&&
          second.created==1&&second.attached==1,"real DSO V2 query over V1 descriptor layout");
    run(w,other,second,QUERY_PROJECT);check(second.session!=p.session&&second.visited==3&&second.guard_checks==1,"foreign session token refused");
    check(d::native_session_close(other)==VNG_OK&&second.detached==1&&second.destroyed==1,"V2 DSO ownership cleanup");
    check(e::ecs_despawn(w.ecs,first)==e::ECS_OK,"structural lock released");
    auto new_first=spawn(w,true,false,false,false,false,21);
    check(new_first.index==first.index&&new_first.generation!=first.generation,"reused entity generation");
    run(w,session,p,QUERY_PROJECT);check(p.visited==3&&p.sum==41,"actual new generation selected");
    check(d::native_session_close(session)==VNG_OK&&p.detached==1,"V2 close");
    destroy(w);
}
void encode_fail(){
    auto w=create(8);spawn(w,true,false,false,false,false,5);
    auto ent=spawn(w,true,false,false,false,false,6);
    const Score invalid{101,42};check(e::ecs_set(w.ecs,ent,w.score,&invalid)==e::ECS_OK,"invalid native producer test");
    QueryExpected expected[8]{};QueryProbe p{};p.expected=expected;p.entity_limit=8;p.capacity=8;
    d::NativeSession *session{};auto module=query_fixture_module();
    check(d::native_session_open(w.db,module,VNG_ECSDB_CAPS_V2,&p,&session)==VNG_OK,"invalid wire fixture open");
    run(w,session,p,QUERY_ENCODE_FAIL);
    check(!p.batches&&!p.visited,"invalid component never reaches visitor");
    const Score valid{8,42};check(e::ecs_set(w.ecs,ent,w.score,&valid)==e::ECS_OK,"fix invalid producer");
    run(w,session,p,QUERY_PROJECT);check(p.sum==13&&p.visited==2,"read scope recovers");
    check(d::native_session_close(session)==VNG_OK,"invalid fixture close");destroy(w);
}
struct GuardProbe {World *w{};d::NativeSession *other{};e::EcsEntity target{};uint32_t checks{};};
extern "C" vng_status guard_attach(void *,const vng_ecsdb_api_v1 *api){return vng_ecsdb_api_as_v2(api)?VNG_OK:VNG_INVALID;}
extern "C" void guard_detach(void *,const vng_ecsdb_api_v1 *){}
extern "C" vng_status throw_visit(void *user,const vng_entity *,const void *,uint32_t,uint64_t){
    auto &g=*static_cast<GuardProbe *>(user);
    e::ecs_unlock_structure(g.w->ecs); // cannot release the independent read phase
    const Score changed{99,42};
    e::EcsQuery q{};e::EcsBatch batch{};
    if(e::ecs_query_begin(g.w->ecs,{&g.w->score,1},{},&q)!=e::ECS_OK||
       e::ecs_query_next(&q,&batch)!=e::ECS_OK||
       !e::ecs_batch_column_const(&batch,g.w->score,nullptr)||
       e::ecs_batch_column(&batch,g.w->score,nullptr)||
       e::ecs_get(g.w->ecs,g.target,g.w->score)||
       e::ecs_set(g.w->ecs,g.target,g.w->score,&changed)==e::ECS_OK||
       e::ecs_despawn(g.w->ecs,g.target)==e::ECS_OK||
       e::ecs_lock_structure(g.w->ecs)||e::ecs_lock_read(g.w->ecs)||
       d::native_session_tick(g.other,1)!=VNG_BAD_STATE||
       d::native_session_close(g.other)!=VNG_BAD_STATE)return VNG_INVALID;
    ++g.checks;throw 1; // host catches at the synchronous query boundary
}
extern "C" vng_status guard_tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t){
    const auto *v2=vng_ecsdb_api_as_v2(api);vng_entity ents[2]{};
    const vng_query_v2 q{nullptr,0,nullptr,0,VNG_ECSDB_NO_PROJECTION,2,ents,nullptr,0};
    if(!v2||v2->query(api->context,&q,throw_visit,user)!=VNG_BACKEND_ERROR)return VNG_INVALID;
    char diagnostic[128]{};if(api->last_error(api->context,diagnostic,sizeof(diagnostic))!=VNG_OK||!strstr(diagnostic,"threw"))return VNG_INVALID;
    return v2->query(api->context,&q,unused_visit,nullptr);
}
extern "C" vng_status inert_attach(void *,const vng_ecsdb_api_v1 *){return VNG_OK;}
extern "C" vng_status inert_tick(void *,const vng_ecsdb_api_v1 *,uint64_t){return VNG_OK;}
void guards(){
    auto w=create(8);auto ent=spawn(w,true,false,false,false,false,5);
    vng_native_module_v1 inert{VNG_ECSDB_ABI_V1,sizeof(inert),0,inert_attach,inert_tick,guard_detach};
    d::NativeSession *other{};check(d::native_session_open(w.db,inert,0,nullptr,&other)==VNG_OK,"inert V1 session");
    GuardProbe p{&w,other,ent,0};d::NativeSession *session{};
    const vng_native_module_v1 guard{VNG_ECSDB_ABI_V2,sizeof(guard),VNG_ECSDB_READ|VNG_ECSDB_QUERY,guard_attach,guard_tick,guard_detach};
    check(d::native_session_open(w.db,guard,VNG_ECSDB_READ|VNG_ECSDB_QUERY,&p,&session)==VNG_OK,"C++ query guard open");
    check(d::native_session_tick(session,1)==VNG_OK&&p.checks==1&&e::ecs_alive(w.ecs,ent),"visitor exception, foreign host reentry and structure lock");
    const auto *value=static_cast<const Score *>(e::ecs_get_const(w.ecs,ent,w.score));
    check(value&&value->value==5,"protected native value unchanged");
    const Score after{6,42};
    check(e::ecs_get(w.ecs,ent,w.score)&&e::ecs_set(w.ecs,ent,w.score,&after)==e::ECS_OK&&
          e::ecs_despawn(w.ecs,ent)==e::ECS_OK,"read lock released on exception");
    check(d::native_session_close(session)==VNG_OK&&d::native_session_close(other)==VNG_OK,"both sessions close");
    destroy(w);
}
struct GateProbe {vng_status expected{};uint32_t checks{};};
extern "C" vng_status gate_tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t){
    auto &g=*static_cast<GateProbe *>(user);
    const auto *v2=vng_ecsdb_api_as_v2(api);vng_entity ents[2]{};
    const vng_query_v2 q{nullptr,0,nullptr,0,VNG_ECSDB_NO_PROJECTION,2,ents,nullptr,0};
    if(!v2||v2->query(api->context,&q,unused_visit,nullptr)!=g.expected)return VNG_INVALID;
    ++g.checks;return VNG_OK;
}
void gate(){
    auto w=create(4);spawn(w,true,false,false,false,false,5);
    vng_native_module_v1 m{VNG_ECSDB_ABI_V2,sizeof(m),VNG_ECSDB_READ,guard_attach,gate_tick,guard_detach};
    GateProbe probe{VNG_DENIED,0};d::NativeSession *s{};
    check(d::native_session_open(w.db,m,VNG_ECSDB_READ,&probe,&s)==VNG_OK&&d::native_session_tick(s,1)==VNG_OK&&probe.checks==1,
          "optional V2 extension cannot query without explicit grant");
    check(d::native_session_close(s)==VNG_OK,"no query grant close");
    probe={VNG_BAD_STATE,0};
    check(d::native_session_open(w.db,m,VNG_ECSDB_READ|VNG_ECSDB_QUERY,&probe,&s)==VNG_OK&&
          e::ecs_lock_structure(w.ecs)&&d::native_session_tick(s,1)==VNG_OK&&!e::ecs_lock_structure(w.ecs),
          "preexisting exclusive lock not stolen or released");
    e::ecs_unlock_structure(w.ecs);probe.expected=VNG_OK;
    check(d::native_session_tick(s,1)==VNG_OK&&probe.checks==2&&d::native_session_close(s)==VNG_OK,
          "query succeeds after original lock owner releases");
    destroy(w);
}
constexpr uint32_t wide_count=70;
struct WideProbe {uint32_t indices[wide_count],rows{};};
extern "C" vng_status count_visit(void *user,const vng_entity *ents,const void *wire,uint32_t count,uint64_t stride){
    auto &p=*static_cast<WideProbe *>(user);if(!ents||wire||stride||!count)return VNG_INVALID;p.rows+=count;return VNG_OK;
}
extern "C" vng_status wide_tick(void *user,const vng_ecsdb_api_v1 *api,uint64_t){
    auto &p=*static_cast<WideProbe *>(user);const auto *v2=vng_ecsdb_api_as_v2(api);
    vng_entity ents[2]{};const vng_query_v2 q{p.indices,wide_count,nullptr,0,VNG_ECSDB_NO_PROJECTION,2,ents,nullptr,0};
    return v2?v2->query(api->context,&q,count_visit,&p):vng_status(VNG_INVALID);
}
void wide_filters(){
    auto *w=e::ecs_create({4,wide_count,4});check(w,"wide ECS");
    char keys[wide_count][16]{};s::Schema schemas[wide_count]{};d::Binding bindings[wide_count]{};
    e::EcsComponent ids[wide_count]{};
    for(uint32_t i=0;i<wide_count;++i){
        snprintf(keys[i],sizeof(keys[i]),"tag_%03u",wide_count-1-i);
        schemas[i]={keys[i],keys[i],nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
        check(e::ecs_register(w,schemas[i].storage,ids+i)==e::ECS_OK,"wide type");
        bindings[i]={schemas+i,ids[i]};
    }
    auto *db=d::database_create(w,bindings,wide_count,4096);check(db,"wide registry");
    e::EcsEntity all{},partial{};
    check(e::ecs_spawn(w,{ids,wide_count},&all)==e::ECS_OK&&e::ecs_spawn(w,{ids,wide_count-1},&partial)==e::ECS_OK,"wide compositions");
    WideProbe probe{};for(uint32_t i=0;i<wide_count;++i)probe.indices[i]=wide_count-1-i;
    const vng_native_module_v1 m{VNG_ECSDB_ABI_V2,sizeof(m),VNG_ECSDB_READ|VNG_ECSDB_QUERY,guard_attach,wide_tick,guard_detach};
    d::NativeSession *session{};
    check(d::native_session_open(db,m,VNG_ECSDB_READ|VNG_ECSDB_QUERY,&probe,&session)==VNG_OK&&
          d::native_session_tick(session,1)==VNG_OK&&probe.rows==1&&d::native_session_close(session)==VNG_OK,
          "70 required types, unsorted registry indices, no machine-word filter limit");
    d::database_destroy(db);e::ecs_destroy(w);
}
double now(){timespec t{};check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"clock");return double(t.tv_sec)*1e3+t.tv_nsec/1e6;}
int compare(const void *p,const void *q){const auto a=*static_cast<const double *>(p),b=*static_cast<const double *>(q);return (a>b)-(a<b);}
void benchmark(){
    constexpr uint32_t count=100000,runs=30;
    auto w=create(count);auto *ids=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    auto *expected=static_cast<QueryExpected *>(calloc(count,sizeof(QueryExpected)));check(ids&&expected,"benchmark buffers");
    const Score initial{3,42};const e::EcsComponent a[]{w.score};const void *av[]{&initial};
    const e::EcsComponent b[]{w.score,w.blocked};const void *bv[]{&initial,nullptr};
    check(e::ecs_spawn_many_values(w.ecs,{a,1},av,count/2,ids)==e::ECS_OK&&
          e::ecs_spawn_many_values(w.ecs,{b,2},bv,count/2,ids+count/2)==e::ECS_OK,"100k actual dense entities, two archetypes");
    uint64_t expected_sum=0;
    for(uint32_t i=0;i<count;++i){const Score v{i%101,42};expected_sum+=v.value;
        check(e::ecs_set(w.ecs,ids[i],w.score,&v)==e::ECS_OK,"benchmark native value");}
    QueryProbe p{};p.expected=expected;p.entity_limit=count;p.capacity=128;
    auto module=query_fixture_module();d::NativeSession *session{};
    check(d::native_session_open(w.db,module,VNG_ECSDB_READ|VNG_ECSDB_QUERY,&p,&session)==VNG_OK,"benchmark session");
    const auto bytes=e::ecs_stats(w.ecs).allocated_bytes;
    constexpr uint32_t sequence[]{QUERY_UNBATCHED,QUERY_PROJECT,QUERY_PROJECT,QUERY_UNBATCHED,QUERY_PROJECT,QUERY_UNBATCHED,QUERY_UNBATCHED,QUERY_PROJECT};
    constexpr uint32_t workloads[]{1,2};
    for(uint32_t workload:workloads)for(uint32_t mode:sequence){
        prepare(w,p,mode,true);p.profile=workload;
        check(d::native_session_tick(session,1)==VNG_OK&&p.sum==expected_sum,"warm exact rows");
        double times[runs]{};
        for(uint32_t i=0;i<runs;++i){const auto start=now();
            check(d::native_session_tick(session,1)==VNG_OK&&p.sum==expected_sum&&p.visited==count,"actual C query exact rows");
            times[i]=now()-start;
        }
        qsort(times,runs,sizeof(double),compare);
        printf("100k %s %s: p50 %.6f ms p95 %.6f ms, batches=%u sum=%llu\n",workload==1?"dense":"mixed-sparse",mode==QUERY_PROJECT?"projected":"per-entity",
            (times[14]+times[15])*.5,times[28],p.batches,(unsigned long long)p.sum);
    }
    check(e::ecs_stats(w.ecs).allocated_bytes==bytes,"no ECS memory growth");
    printf("ECS allocated %zu B, session filter scratch %zu B, caller batch scratch %zu B, all rows exact\n",
        bytes,size_t(s::registry_count(w.db))*sizeof(e::EcsComponent),size_t(p.capacity)*(sizeof(vng_entity)+4));
    check(d::native_session_close(session)==VNG_OK,"benchmark close");
    free(expected);free(ids);destroy(w);
}
}
int main(int argc,char **argv){
    check(argc==2||argc==3,"query plugin and optional --scale");
    if(argc==3&&strcmp(argv[2],"--bench-only")==0){benchmark();return 0;}
    correctness(argv[1]);encode_fail();guards();gate();wide_filters();
    if(argc==3&&strcmp(argv[2],"--scale")==0)benchmark();
    puts("Native ECSDB V2: real C11 and C++ composition query, projection, bounds, lifetime, DSO and V1 negotiation PASS");
}
