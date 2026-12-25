#include "native_test_support.hpp"
#include "veingine/ecsdb/managed.hpp"
#include "veingine/loop/core.hpp"
#include <string.h>
namespace d=veingine::ecsdb;
namespace e=veingine::ecs;
namespace sch=veingine::schedule;
namespace loop=veingine::loop;
namespace {
using namespace d::test;
struct Probe {uint32_t mode,created,attached,ticks,detached,destroyed,cleanup_status;vng_entity own;};
vng_status open(const Fixture &f,const d::ManagedPlugin &plugin,uint32_t caps,Probe &probe,d::NativeSession **out,char *error,size_t capacity){
    Probe *p=&probe;return d::native_session_open_managed(f.db,plugin,caps,&p,sizeof(p),out,error,capacity);
}
}
int main(int argc,char **argv){
    check(argc==5,"hostfxr, runtimeconfig, assembly, unavailable config arguments");
    auto f=create();const d::ManagedPlugin plugin{argv[1],argv[2],argv[3],"Veingine.Tests.Fixture, Veingine.ManagedFixture","Entry"};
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
    destroy(f);puts("Actual .NET managed plugin: lifecycle, two sessions, fixed ECS draft/read/write and faults passed");return 0;
}
