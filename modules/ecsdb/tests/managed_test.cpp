#include "native_test_support.hpp"
#include "veingine/ecsdb/managed.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/atomic.hpp"
#include <string.h>
#include <time.h>
#if defined(VEINGINE_TEST_MANAGED_MUTEX_FAULTS)
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
namespace {
bool fail_managed_lock{},fail_managed_unlock{};
}
extern "C" int __real_pthread_mutex_lock(pthread_mutex_t *);
extern "C" int __real_pthread_mutex_unlock(pthread_mutex_t *);
extern "C" int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex){
    return fail_managed_lock?EIO:__real_pthread_mutex_lock(mutex);
}
extern "C" int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex){
    return fail_managed_unlock?EIO:__real_pthread_mutex_unlock(mutex);
}
#endif
namespace d=veingine::ecsdb;
namespace schema=veingine::schema;
namespace e=veingine::ecs;
namespace sch=veingine::schedule;
namespace loop=veingine::loop;
namespace {
using namespace d::test;
struct Probe {uint32_t mode,created,attached,ticks,detached,destroyed,cleanup_status;vng_entity own;uint32_t query_count,query_guards;uint64_t query_sum;};
vng_status open(const Fixture &f,const d::ManagedPlugin &plugin,uint32_t caps,Probe &probe,d::NativeSession **out,char *error,size_t capacity){
    Probe *p=&probe;return d::native_session_open_managed(f.db,plugin,caps,&p,sizeof(p),out,error,capacity);
}
namespace t=veingine::threading;
struct ParallelManaged {
    const d::ManagedPlugin *plugin{};
    t::AtomicWord32 ready{},go{};
    uint32_t completed[2]{};
};
void open_owned_sessions(ParallelManaged &p,uint32_t index){
    for(uint32_t i=0;i<4;++i){
        Fixture f=create();Probe probe{};d::NativeSession *s=nullptr;char error[256]{};
        check(open(f,*p.plugin,VNG_ECSDB_CAPS_V1,probe,&s,error,sizeof(error))==VNG_OK,
            "parallel managed host entry");
        check(d::native_session_tick(s,16666667)==VNG_OK&&probe.ticks==1&&get(f,probe.own)&&
              get(f,probe.own)->value==7&&get(f,probe.own)->unreflected==42,"parallel managed ECS tick");
        check(d::native_session_close(s)==VNG_OK&&probe.detached==1&&probe.destroyed==1,"parallel managed owner close");
        destroy(f);++p.completed[index];
    }
}
void *managed_worker(void *opaque){
    auto &p=*static_cast<ParallelManaged *>(opaque);
    t::atomic_store_release(p.ready,1);
    while(!t::atomic_load_acquire(p.go))t::yield();
    open_owned_sessions(p,1);return nullptr;
}
void parallel_managed_host(const d::ManagedPlugin &plugin){
    ParallelManaged p{&plugin};t::Thread worker{};
    check(!t::thread_start(&worker,managed_worker,&p),"parallel managed worker start");
    while(!t::atomic_load_acquire(p.ready))t::yield();
    t::atomic_store_release(p.go,1);
    open_owned_sessions(p,0);
    check(!t::thread_join(&worker)&&p.completed[0]==4&&p.completed[1]==4,"parallel managed cold/warm opens");
    puts("Managed runtime: eight actual sessions on separate owner threads/worlds PASS");
}
struct Mark {uint64_t token;uint32_t value;};
constexpr Mark mark_initial{UINT64_MAX,0};
constexpr schema::Property mark_fields[]{{"token","Token",schema::PropertyType::u64,offsetof(Mark,token),0},
    {"value","Value",schema::PropertyType::u32,offsetof(Mark,value),0}};
constexpr schema::Schema mark{"mark","Mark",mark_fields,&mark_initial,{sizeof(Mark),alignof(Mark),e::ECS_SPARSE},2,false};
void projected_check(const d::ManagedPlugin &plugin){
    Fixture f{};e::EcsComponent mark_id{};f.ecs=e::ecs_create({8,8,8});
    check(f.ecs&&e::ecs_register(f.ecs,score.storage,&f.score)==e::ECS_OK&&
          e::ecs_register(f.ecs,tag.storage,&f.tag)==e::ECS_OK&&
          e::ecs_register(f.ecs,mark.storage,&mark_id)==e::ECS_OK&&
          e::ecs_require(f.ecs,f.score,f.tag)==e::ECS_OK,"managed V3 registry");
    const d::Binding bindings[]{{&score,f.score},{&tag,f.tag},{&mark,mark_id}};
    f.db=d::database_create(f.ecs,bindings,3,4096);check(f.db,"managed V3 ECSDB");
    const e::EcsComponent types[]{f.score,mark_id};
    e::EcsEntity ent[3]{};
    for(uint32_t i=0;i<3;++i){
        check(e::ecs_spawn(f.ecs,{types,2},ent+i)==e::ECS_OK,"managed V3 entity");
        const Score v{7+i,42};const Mark m{UINT64_MAX,2*v.value+1};
        check(e::ecs_set(f.ecs,ent[i],f.score,&v)==e::ECS_OK&&e::ecs_set(f.ecs,ent[i],mark_id,&m)==e::ECS_OK,"managed V3 native values");
    }
    auto projected=plugin;projected.method="ProjectedEntry";
    Probe p{};d::NativeSession *s{};char error[256]{};
    check(open(f,projected,VNG_ECSDB_CAPS_V2,p,&s,error,sizeof(error))==VNG_INVALID&&!s&&!p.created,
        "actual C# V3 capability denied before create");
    check(open(f,projected,VNG_ECSDB_CAPS_V3,p,&s,error,sizeof(error))==VNG_OK&&p.attached==1,"actual CLR V3 attach");
    auto *schedule=sch::schedule_create(f.ecs,nullptr,{1,0,0});sch::SystemId id{};
    check(schedule&&sch::schedule_add(schedule,{sch::Phase::Fixed,fixed,s,nullptr,0,false,0},&id)==sch::SCHEDULE_OK&&
        sch::schedule_compile(schedule)==sch::SCHEDULE_OK,"managed V3 schedule");
    loop::LoopState ls{};
    check(loop::loop_init(&ls,{16666667,16666667,1,0},0)==loop::LOOP_OK&&
        loop::loop_frame(&ls,16666667,sch::schedule_callbacks(schedule))==loop::LOOP_OK&&
        p.query_count==3&&p.query_sum==75&&p.query_guards==3,"actual CLR multi-column selected wire");
    sch::schedule_destroy(schedule);
    check(e::ecs_entity_count(f.ecs)==3&&e::ecs_alive(f.ecs,ent[0])&&d::native_session_close(s)==VNG_OK&&
        p.detached==1&&p.destroyed==1,"managed V3 cleanup");
    destroy(f);
    puts("Actual .NET V3: multi-component selected projection, exact u64, capability and read-phase guards PASS");
}
double now(){timespec t{};check(!clock_gettime(CLOCK_MONOTONIC,&t),"managed query clock");return double(t.tv_sec)*1e3+t.tv_nsec/1e6;}
int compare(const void *p,const void *q){const auto a=*static_cast<const double *>(p),b=*static_cast<const double *>(q);return (a>b)-(a<b);}
void query_benchmark(const d::ManagedPlugin &plugin){
    constexpr uint32_t count=100000,runs=30;
    Fixture f{};f.ecs=e::ecs_create({count,8,8});e::EcsComponent extra{};
    check(f.ecs&&e::ecs_register(f.ecs,score.storage,&f.score)==e::ECS_OK&&
          e::ecs_register(f.ecs,tag.storage,&f.tag)==e::ECS_OK&&
          e::ecs_register(f.ecs,{0,1,e::ECS_ARCHETYPE},&extra)==e::ECS_OK&&
          e::ecs_require(f.ecs,f.score,f.tag)==e::ECS_OK,"managed benchmark registry");
    const d::Binding bindings[]{{&score,f.score},{&tag,f.tag}};
    f.db=d::database_create(f.ecs,bindings,2,4096);check(f.db,"managed benchmark ECSDB");
    auto *ids=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));check(ids,"managed benchmark entities");
    const e::EcsComponent first[]{f.score},second[]{f.score,extra};
    const void *a[]{&initial},*b[]{&initial,nullptr};
    check(e::ecs_spawn_many_values(f.ecs,{first,1},a,count/2,ids)==e::ECS_OK&&
          e::ecs_spawn_many_values(f.ecs,{second,2},b,count/2,ids+count/2)==e::ECS_OK,"managed actual 100k two archetypes");
    uint64_t sum=0;
    for(uint32_t i=0;i<count;++i){const Score v{ids[i].index%101,42};sum+=v.value;
        check(e::ecs_set(f.ecs,ids[i],f.score,&v)==e::ECS_OK,"managed benchmark native value");}
    Probe p{};d::NativeSession *session{};
    check(open(f,plugin,VNG_ECSDB_READ|VNG_ECSDB_QUERY,p,&session,nullptr,0)==VNG_OK,"managed benchmark V2 session");
    const auto bytes=e::ecs_stats(f.ecs).allocated_bytes;
    constexpr uint32_t sequence[]{5,4,4,5,4,5,5,4};
    constexpr uint32_t workloads[]{0,2};
    for(uint32_t workload:workloads)for(uint32_t mode:sequence){
        p.mode=mode+workload;check(d::native_session_tick(session,1)==VNG_OK&&p.query_count==count&&p.query_sum==sum,"managed warm exact all rows");
        double times[runs]{};
        for(uint32_t k=0;k<runs;++k){const auto start=now();
            check(d::native_session_tick(session,1)==VNG_OK&&p.query_count==count&&p.query_sum==sum,"managed exact 100k query");
            times[k]=now()-start;
        }
        qsort(times,runs,sizeof(double),compare);
        printf("Managed 100k %s %s: p50 %.6f ms p95 %.6f ms sum=%llu\n",workload?"mixed-sparse":"dense",mode==4?"projected":"per-entity",
            (times[14]+times[15])*.5,times[28],(unsigned long long)p.query_sum);
    }
    check(e::ecs_stats(f.ecs).allocated_bytes==bytes&&d::native_session_close(session)==VNG_OK&&p.destroyed==1,"managed no ECS growth and release");
    printf("Managed query ECS allocated %zu B, batch scratch 2560 B, all rows exact\n",bytes);
    free(ids);destroy(f);
}
}
int main(int argc,char **argv){
    check(argc==5||argc==6,"hostfxr, runtimeconfig, assembly, unavailable config and optional --scale");
    auto f=create();const d::ManagedPlugin plugin{argv[1],argv[2],argv[3],"Veingine.Tests.Fixture, Veingine.ManagedFixture","Entry"};
#if defined(VEINGINE_TEST_MANAGED_MUTEX_FAULTS)
    {
        Probe failure{};d::NativeSession *none=nullptr;char reason[256]{};
        fail_managed_lock=true;
        const auto status=open(f,plugin,VNG_ECSDB_CAPS_V1,failure,&none,reason,sizeof(reason));
        fail_managed_lock=false;
        check(status==VNG_BACKEND_ERROR&&!none&&!failure.created&&strstr(reason,"mutex acquisition failed"),
              "managed first lock failure before runtime load is recoverable");
        const pid_t child=fork();
        check(child>=0,"managed unlock fault child");
        if(child==0){
            const rlimit limit{0,0};setrlimit(RLIMIT_CORE,&limit);
            fail_managed_unlock=true;
            (void)open(f,plugin,VNG_ECSDB_CAPS_V1,failure,&none,reason,sizeof(reason));
            _exit(92);
        }
        int child_status{};pid_t result;
        do{result=waitpid(child,&child_status,0);}while(result<0&&errno==EINTR);
        check(result==child&&WIFSIGNALED(child_status)&&WTERMSIG(child_status)==SIGABRT,
              "managed admitted unlock failure fails-stop after actual runtime load");
    }
#endif
    parallel_managed_host(plugin);
    char error[256]{};Probe p{};d::NativeSession *session=nullptr;
    auto invalid=plugin;invalid.runtime_config_path="relative.json";
    check(open(f,invalid,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_INVALID&&!session&&!p.created,"reject relative config");
    char missing[4096]{};check(snprintf(missing,sizeof(missing),"%s.missing",argv[3])>0,"missing path fixture");
    invalid=plugin;invalid.assembly_path=missing;
    check(open(f,invalid,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_NOT_FOUND&&!session&&!p.created,"reject missing assembly");
    invalid=plugin;invalid.runtime_config_path=argv[4];
    check(open(f,invalid,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&!session&&!p.created,"actual unavailable runtime fails before create");
    invalid=plugin;invalid.method="Missing";
    check(open(f,invalid,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&!session&&!p.created,"actual CLR missing method");
    invalid=plugin;invalid.method="BadVersion";
    check(open(f,invalid,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_INVALID&&!session&&!p.created,"wrong managed descriptor version");
    check(open(f,plugin,VNG_ECSDB_READ,p,&session,error,sizeof(error))==VNG_INVALID&&!session&&!p.created,"capability refusal before create");
    p.mode=1;check(open(f,plugin,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&!session&&p.created==1&&!p.destroyed,"managed create exception translated");
    p={};p.mode=2;check(open(f,plugin,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&!session&&p.created==1&&p.attached==1&&!p.detached&&p.destroyed==1,"managed failed attach cleans owned GCHandle");
    p={};p.mode=3;check(open(f,plugin,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_OK,"actual CLR opens fault fixture");
    check(d::native_session_tick(session,1)==VNG_BACKEND_ERROR&&d::native_session_tick(session,1)==VNG_FAULTED&&p.ticks==1,"managed tick exception translated/no replay");
    check(d::native_session_close(session)==VNG_OK&&p.detached==1&&p.destroyed==1,"faulted managed state closed");session=nullptr;
    p={};check(open(f,plugin,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_OK,"managed fixture opens");
    constexpr uint64_t step_ns=16666667;
    auto *schedule=sch::schedule_create(f.ecs,nullptr,{1,1,0});check(schedule,"actual fixed schedule");
    const sch::Access access{f.score,sch::AccessMode::Write};sch::SystemId id{};
    check(sch::schedule_add(schedule,{sch::Phase::Fixed,fixed,session,&access,1,false,1},&id)==sch::SCHEDULE_OK&&sch::schedule_compile(schedule)==sch::SCHEDULE_OK,"managed fixed schedule registration");
    loop::LoopState ls{};check(loop::loop_init(&ls,{step_ns,step_ns,1,0},0)==loop::LOOP_OK,"fixed loop");
    const auto cb=sch::schedule_callbacks(schedule);
    check(loop::loop_frame(&ls,step_ns,cb)==loop::LOOP_OK&&p.ticks==1&&get(f,p.own)&&get(f,p.own)->value==7&&get(f,p.own)->unreflected==42&&e::ecs_has(f.ecs,{p.own.index,p.own.generation},f.tag),"managed draft and actual required component");
    check(loop::loop_frame(&ls,step_ns*2,cb)==loop::LOOP_OK&&p.ticks==2&&get(f,p.own)->value==8&&get(f,p.own)->unreflected==42,"canonical read then reflected write preserves native field");
    sch::schedule_destroy(schedule);
    Probe other{};d::NativeSession *second=nullptr;
    check(open(f,plugin,VNG_ECSDB_CAPS_V1,other,&second,error,sizeof(error))==VNG_OK&&d::native_session_tick(second,step_ns)==VNG_OK&&other.own.session!=p.own.session&&get(f,other.own)->value==7,"independent managed GCHandle/session identity");
    check(d::native_session_close(second)==VNG_OK&&other.destroyed==1&&other.detached==1,"close second managed session");
    check(d::native_session_close(session)==VNG_OK&&p.created==1&&p.attached==1&&p.detached==1&&p.destroyed==1&&p.cleanup_status==VNG_BAD_STATE,"managed cleanup exactly once, no detach mutation");
    // Actual C# V2 plugin uses the same V1 descriptor layout; earlier V1
    // sessions still received exact size/version and their normal callbacks.
    auto query_plugin=plugin;query_plugin.method="QueryEntry";
    Probe query{};d::NativeSession *qs{};
    check(open(f,query_plugin,VNG_ECSDB_CAPS_V1,query,&qs,error,sizeof(error))==VNG_INVALID&&
          !qs&&!query.created,"managed V2 required capability refused by old grant");
    const Score extra_score{9,42};const e::EcsComponent ids[]{f.score};const void *values[]{&extra_score};
    e::EcsEntity extra{};
    check(e::ecs_spawn_many_values(f.ecs,{ids,1},values,1,&extra)==e::ECS_OK,"existing native entity for managed query");
    check(open(f,query_plugin,VNG_ECSDB_CAPS_V2,query,&qs,error,sizeof(error))==VNG_OK,"actual C# V2 query open");
    auto *query_schedule=sch::schedule_create(f.ecs,nullptr,{1,2,0});check(query_schedule,"managed query schedule");
    const sch::Access query_access[]{{f.score,sch::AccessMode::Read},{f.tag,sch::AccessMode::Read}};
    check(sch::schedule_add(query_schedule,{sch::Phase::Fixed,fixed,qs,query_access,2,false,1},&id)==sch::SCHEDULE_OK&&
          sch::schedule_compile(query_schedule)==sch::SCHEDULE_OK,"managed exclusive read system");
    loop::LoopState qls{};
    check(loop::loop_init(&qls,{step_ns,step_ns,1,0},0)==loop::LOOP_OK&&
          loop::loop_frame(&qls,step_ns,sch::schedule_callbacks(query_schedule))==loop::LOOP_OK&&
          query.query_count==3&&query.query_sum==24&&query.query_guards==3,
          "actual C# V2 query of existing native and managed-created required-tag entities");
    sch::schedule_destroy(query_schedule);
    check(e::ecs_entity_count(f.ecs)==3&&e::ecs_alive(f.ecs,extra)&&
          d::native_session_close(qs)==VNG_OK&&query.destroyed==1,"managed query guards and cleanup");
    destroy(f);if(argc!=6||strcmp(argv[5],"--legacy-only")!=0)projected_check(plugin);if(argc==6&&strcmp(argv[5],"--scale")==0)query_benchmark(query_plugin);puts("Actual .NET managed plugin: V1 lifecycle and V2 composition query, canonical wire and guards passed");return 0;
}
