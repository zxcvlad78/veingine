#include "../benchmark_util.hpp"
#include "veingine/ecsdb/native.hpp"
#if VEINGINE_MANAGED_DEMO
#include "veingine/ecsdb/managed.hpp"
#endif
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <stdio.h>
#include <string.h>

namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
namespace {
struct Counter {uint32_t value;};
constexpr Counter zero{};
constexpr s::Property fields[]{{"value","Value",s::PropertyType::u32,offsetof(Counter,value),0}};
constexpr s::Schema counter{"counter","Counter",fields,&zero,{sizeof(Counter),alignof(Counter),e::ECS_ARCHETYPE},1,false};
}
int main(int argc,char **argv){
    uint32_t ticks=5;const char *plugin=nullptr;
#if VEINGINE_MANAGED_DEMO
    d::ManagedPlugin managed{};
    managed.type="Veingine.Examples.Counter, Veingine.ManagedCounter";managed.method="Entry";
#endif
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--plugin")&&i+1<argc&&!plugin)plugin=argv[++i];
#if VEINGINE_MANAGED_DEMO
        else if(!strcmp(argv[i],"--hostfxr")&&i+1<argc&&!managed.hostfxr_path)managed.hostfxr_path=argv[++i];
        else if(!strcmp(argv[i],"--runtime-config")&&i+1<argc&&!managed.runtime_config_path)managed.runtime_config_path=argv[++i];
        else if(!strcmp(argv[i],"--assembly")&&i+1<argc&&!managed.assembly_path)managed.assembly_path=argv[++i];
#endif
        else if(!strcmp(argv[i],"--ticks")&&i+1<argc){
            if(!veingine::examples::bounded_decimal(argv[++i],1000000,&ticks)||!ticks)return 2;
        }else return 2;
    }
#if VEINGINE_MANAGED_DEMO
    const bool any_managed=managed.hostfxr_path||managed.runtime_config_path||managed.assembly_path;
    if(any_managed&&(!managed.hostfxr_path||!managed.runtime_config_path||!managed.assembly_path||plugin))return 2;
    if(!plugin&&!any_managed){fprintf(stderr,"Usage: %s --plugin ABSOLUTE_LIBRARY_PATH | --hostfxr ABSOLUTE_HOSTFXR --runtime-config ABSOLUTE_JSON --assembly ABSOLUTE_DLL [--ticks N]\n",argv[0]);return 2;}
#else
    if(!plugin){fprintf(stderr,"Usage: %s --plugin ABSOLUTE_LIBRARY_PATH [--ticks N]\n",argv[0]);return 2;}
#endif
    e::EcsWorld *world=e::ecs_create({1,1,2});e::EcsComponent component{};
    d::Database *db=nullptr;d::NativeSession *session=nullptr;
    char error[256]{};bool ok=false;
    do{
        if(!world||e::ecs_register(world,counter.storage,&component)!=e::ECS_OK)break;
        const d::Binding binding{&counter,component};db=d::database_create(world,&binding,1,sizeof(Counter));
        if(!db)break;
        constexpr uint32_t granted=VNG_ECSDB_READ|VNG_ECSDB_COMPOSE|VNG_ECSDB_WRITE;
        vng_status opened=VNG_INVALID;
#if VEINGINE_MANAGED_DEMO
        if(any_managed)opened=d::native_session_open_managed(db,managed,granted,nullptr,0,&session,error,sizeof(error));
        else
#endif
        opened=d::native_session_open_library(db,plugin,granted,nullptr,0,&session,error,sizeof(error));
        if(opened!=VNG_OK)break;
        constexpr uint64_t step_ns=16666667;
        uint32_t n=0;
        for(;n<ticks;++n)if(d::native_session_tick(session,step_ns)!=VNG_OK)break;
        if(n!=ticks){snprintf(error,sizeof(error),"%s",d::native_session_error(session));break;}
        e::EcsQuery query{};e::EcsBatch rows{};
        if(e::ecs_query_begin(world,{&component,1},{},&query)!=e::ECS_OK||e::ecs_query_next(&query,&rows)!=e::ECS_OK||rows.count!=1)break;
        size_t stride{};const auto *actual=static_cast<const Counter *>(e::ecs_batch_column_const(&rows,component,&stride));
        if(!actual||stride!=sizeof(Counter)||actual->value!=ticks)break;
        const uint32_t value=actual->value;if(e::ecs_query_next(&query,&rows)!=e::ECS_END)break;
        printf("Loaded %s plugin: %u ticks, actual ECS counter=%u\n",plugin?"C11":"C#",ticks,value);ok=true;
    }while(false);
    if(d::native_session_close(session)!=VNG_OK)ok=false;
    d::database_destroy(db);e::ecs_destroy(world);
    if(!ok)fprintf(stderr,"Native demonstration failed: %s\n",error);
    return ok?0:1;
}
