#include "native_plugin_fixture.h"
#include "native_test_support.hpp"
#include "veingine/ecsdb/native_plugin.h"
#include "veingine/loop/core.hpp"
#include "veingine/threading/thread.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__linux__)
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace d=veingine::ecsdb;
namespace e=veingine::ecs;
namespace sch=veingine::schedule;
namespace loop=veingine::loop;
namespace {
using d::test::Fixture;
using d::test::initial;
using d::test::check;
using d::test::create;
using d::test::destroy;
using d::test::get;
using d::test::fixed;
extern "C" vng_status close_again(void *session){return d::native_session_close(static_cast<d::NativeSession *>(session));}
vng_status open(const Fixture &f,const char *path,uint32_t caps,NativePluginProbe &probe,d::NativeSession **out,char *error,size_t capacity){
    NativePluginProbe *configuration=&probe;
    const auto status=d::native_session_open_library(f.db,path,caps,&configuration,sizeof(configuration),out,error,capacity);
    if(status==VNG_OK){probe.session=*out;probe.close_again=close_again;}
    return status;
}
void unloaded(const char *path){
#if defined(__linux__) && defined(RTLD_NOLOAD)
    // A simple fixture has no external references; check actual loader state,
    // not just callback counters. General DSOs may remain resident for other
    // references or loader policies, which is not the host's contract.
    void *handle=dlopen(path,RTLD_NOW|RTLD_NOLOAD);
    if(handle)dlclose(handle);
    check(!handle,"fixture handle still resident");
#else
    (void)path;
#endif
}
struct Worker {d::NativeSession *session;vng_status tick{},close{};};
void *other_thread(void *arg){auto &w=*static_cast<Worker *>(arg);w.tick=d::native_session_tick(w.session,1);w.close=d::native_session_close(w.session);return nullptr;}
void invalid_requests(const Fixture &f,const char *c,const char *bad_version,const char *bad_size,const char *missing,const char *throw_query){
    NativePluginProbe probe{};d::NativeSession *out=reinterpret_cast<d::NativeSession *>(uintptr_t(1));
    const auto *sentinel=out;char error[256]{};
    check(open(f,"relative-plugin.so",VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_INVALID&&out==sentinel&&!probe.created,"relative path rejected before load");
    char tiny[2]{'x','x'};
    check(d::native_session_open_library(f.db,"relative",VNG_ECSDB_CAPS_V1,nullptr,0,&out,tiny,sizeof(tiny))==VNG_INVALID&&tiny[1]==0,"bounded diagnostic");
    check(d::native_session_open_library(f.db,c,VNG_ECSDB_CAPS_V1,nullptr,1,&out,error,sizeof(error))==VNG_INVALID&&out==sentinel,"null nonempty configuration rejected");
    check(open(f,c,UINT32_MAX,probe,&out,error,sizeof(error))==VNG_INVALID&&!probe.created&&out==sentinel,"unknown capability rejected before library load");unloaded(c);
    check(open(f,c,VNG_ECSDB_READ,probe,&out,error,sizeof(error))==VNG_INVALID&&!probe.created&&out==sentinel,"plugin required capabilities refused before create");unloaded(c);
    check(open(f,bad_version,VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_INVALID&&strstr(error,"descriptor")&&!probe.created&&out==sentinel,"invalid plugin ABI version");unloaded(bad_version);
    check(open(f,bad_size,VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_INVALID&&strstr(error,"descriptor")&&!probe.created&&out==sentinel,"invalid plugin ABI size");unloaded(bad_size);
    check(open(f,missing,VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_NOT_FOUND&&!probe.created&&out==sentinel,"actual shared library missing entry");unloaded(missing);
    check(open(f,throw_query,VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_BACKEND_ERROR&&strstr(error,"query threw")&&
        !probe.created&&out==sentinel,"C++ query exception unwound while its DSO remains loaded");unloaded(throw_query);
#if defined(__linux__)
    char fifo[]="/tmp/veingine-native-library-XXXXXX";const int fd=mkstemp(fifo);check(fd>=0,"test temporary file");close(fd);
    check(open(f,fifo,VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_BACKEND_ERROR&&out==sentinel&&!probe.created,
        "regular non-library file rejected by actual loader");
    check(unlink(fifo)==0,"remove test empty file");
    check(open(f,fifo,VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_NOT_FOUND&&out==sentinel,"nonexistent absolute file");
    check(mkfifo(fifo,0600)==0,"test FIFO");
    check(open(f,fifo,VNG_ECSDB_CAPS_V1,probe,&out,error,sizeof(error))==VNG_INVALID&&out==sentinel,"reject FIFO before dlopen");
    check(unlink(fifo)==0,"cleanup test FIFO");
#endif
    check(!e::ecs_stats(f.ecs).entities,"invalid loads never publish world changes");
}
void c_lifecycle(Fixture &f,const char *path){
    char error[256]{};d::NativeSession *session=nullptr;NativePluginProbe p{};
    p.fail_create=1;
    check(open(f,path,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&strstr(error,"create failed")&&
        !session&&p.created==1&&!p.destroyed&&!p.state.attached,"failed create retains no owned state");unloaded(path);
    p={};p.fail_attach=1;
    check(open(f,path,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&!session&&
        p.created==1&&p.state.attached==1&&!p.state.detached&&p.destroyed==1&&p.destroy_api_status==VNG_BAD_STATE&&
        !e::ecs_stats(f.ecs).entities,"failed attach destroys owned state before unloading, no detach or mutation");unloaded(path);
    p={};check(open(f,path,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_OK&&session&&p.created==1&&p.state.attached==1,
        "actual C11 DSO opens and attaches");
#if defined(__linux__)
    dlerror();check(!dlsym(RTLD_DEFAULT,VNG_NATIVE_PLUGIN_ENTRY_V1),"RTLD_LOCAL entry not exported globally");dlerror();
#endif
    Worker worker{session};veingine::threading::Thread thread{};
    check(veingine::threading::thread_start(&thread, other_thread, &worker)==0&&veingine::threading::thread_join(&thread)==0&&worker.tick==VNG_BAD_STATE&&
        worker.close==VNG_BAD_STATE&&!p.destroyed&&!p.state.ticks,"wrong thread cannot tick or unload library");
    constexpr uint64_t step_ns=16666667;
    auto *schedule=sch::schedule_create(f.ecs,nullptr,{1,1,0});check(schedule,"actual fixed schedule");
    const sch::Access access{f.score,sch::AccessMode::Write};sch::SystemId id{};
    check(sch::schedule_add(schedule,{sch::Phase::Fixed,fixed,session,&access,1,false,1},&id)==sch::SCHEDULE_OK&&
        sch::schedule_compile(schedule)==sch::SCHEDULE_OK,"loadable C module scheduled");
    loop::LoopState ls{};check(loop::loop_init(&ls,{step_ns,step_ns,1,0},0)==loop::LOOP_OK,"fixed loop");
    const auto cb=sch::schedule_callbacks(schedule);
    check(loop::loop_frame(&ls,step_ns,cb)==loop::LOOP_OK&&p.state.ticks==1&&get(f,p.state.own)&&get(f,p.state.own)->value==7&&
        get(f,p.state.own)->unreflected==42&&e::ecs_has(f.ecs,{p.state.own.index,p.state.own.generation},f.tag),"dynamic C plugin real draft/property/required tag");
    NativePluginProbe other{};d::NativeSession *second{};
    check(open(f,path,VNG_ECSDB_CAPS_V1,other,&second,error,sizeof(error))==VNG_OK&&
        d::native_session_entity(second,{p.state.own.index,p.state.own.generation},&p.state.foreign)==VNG_OK&&
        p.state.foreign.session!=p.state.own.session,"two sessions share code but not identities or state");
    check(d::native_session_close(second)==VNG_OK&&other.destroyed==1&&other.state.detached==1&&
        other.destroy_api_status==VNG_BAD_STATE&&other.destroy_reentry_status==VNG_BAD_STATE,"close one session leaves other loaded; release reentry rejected");
    check(loop::loop_frame(&ls,2*step_ns,cb)==loop::LOOP_OK&&p.state.ticks==2&&!e::ecs_stats(f.ecs).entities,
        "other module reference closed, first still executes and rejects foreign handle");
    sch::schedule_destroy(schedule);
    p.fail_tick=1;check(d::native_session_tick(session,step_ns)==VNG_BACKEND_ERROR&&d::native_session_tick(session,step_ns)==VNG_FAULTED,"faulted dynamic callback not replayed");
    check(d::native_session_close(session)==VNG_OK&&p.state.detached==1&&p.destroyed==1&&p.destroy_api_status==VNG_BAD_STATE&&
        p.destroy_reentry_status==VNG_BAD_STATE,"detach once before destroy then release code");unloaded(path);
    // A new load after complete close starts a clean session and module state.
    p={};session=nullptr;
    check(open(f,path,VNG_ECSDB_CAPS_V1,p,&session,error,sizeof(error))==VNG_OK&&d::native_session_tick(session,step_ns)==VNG_OK&&
        d::native_session_tick(session,step_ns)==VNG_OK&&p.state.ticks==2&&d::native_session_close(session)==VNG_OK,"actual unload/reopen works");unloaded(path);
}
void cpp_lifecycle(Fixture &f,const char *path){
    char error[256]{};NativePluginProbe p{};d::NativeSession *session=nullptr;
    p.throw_stage=NATIVE_THROW_CREATE;
    check(open(f,path,VNG_ECSDB_READ,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&strstr(error,"create threw")&&!session&&!p.destroyed&&p.exception_destroyed==1,"C++ create exception cleanup before unload");unloaded(path);
    p={};p.throw_stage=NATIVE_THROW_ATTACH;
    check(open(f,path,VNG_ECSDB_READ,p,&session,error,sizeof(error))==VNG_BACKEND_ERROR&&strstr(error,"attach threw")&&!session&&
        p.destroyed==1&&!p.state.detached&&p.destroy_api_status==VNG_BAD_STATE&&p.exception_destroyed==1,"C++ attach exception still releases owning library");unloaded(path);
    const e::EcsComponent ids[]{f.score,f.tag};const void *values[]{&initial,nullptr};e::EcsEntity entity{};
    check(e::ecs_spawn_many_values(f.ecs,{ids,2},values,1,&entity)==e::ECS_OK,"host component");
    p={};check(open(f,path,VNG_ECSDB_READ,p,&session,error,sizeof(error))==VNG_OK&&
        d::native_session_entity(session,entity,&p.state.own)==VNG_OK&&d::native_session_tick(session,1)==VNG_OK&&
        p.state.observed==3&&get(f,p.state.own)->value==3,"C++ DSO reads canonical wire, read-only cannot mutate");
    p.throw_stage=NATIVE_THROW_TICK;
    check(d::native_session_tick(session,1)==VNG_BACKEND_ERROR&&strstr(d::native_session_error(session),"tick threw")&&
        d::native_session_tick(session,1)==VNG_FAULTED&&p.exception_destroyed==1,"C++ tick exception contained");
    p.throw_stage=NATIVE_THROW_DETACH;
    check(d::native_session_close(session)==VNG_BACKEND_ERROR&&p.state.detached==1&&p.destroyed==1&&
        p.destroy_api_status==VNG_BAD_STATE&&p.exception_destroyed==2,"detach exception does not skip destroy/unload");unloaded(path);
    p={};session=nullptr;
    check(open(f,path,VNG_ECSDB_READ,p,&session,error,sizeof(error))==VNG_OK,"reopen after detach exception");
    p.throw_stage=NATIVE_THROW_DESTROY;
    check(d::native_session_close(session)==VNG_BACKEND_ERROR&&p.state.detached==1&&p.destroyed==1&&
        p.destroy_reentry_status==VNG_BAD_STATE&&p.exception_destroyed==1,"destroy exception still releases loader reference");unloaded(path);
    check(e::ecs_despawn(f.ecs,entity)==e::ECS_OK,"cleanup host entity");
}
}
int main(int argc,char **argv){
    if(argc!=7)return 2;
    auto f=create();invalid_requests(f,argv[1],argv[3],argv[4],argv[5],argv[6]);
    c_lifecycle(f,argv[1]);cpp_lifecycle(f,argv[2]);
    check(!e::ecs_stats(f.ecs).entities,"all world changes explicitly cleaned");destroy(f);
    puts("Native library: actual separate C11/C++ shared modules, validated entry, lifecycle, fixed ECS, failure/reentry/owner and unload PASS");
}
