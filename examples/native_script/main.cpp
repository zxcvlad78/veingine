#include "counter.h"
#include "../benchmark_util.hpp"
#include "veingine/ecsdb/native.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/component.hpp"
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
    uint32_t ticks=5;
    if(argc!=1&&(argc!=3||strcmp(argv[1],"--ticks")||!veingine::examples::bounded_decimal(argv[2],1000000,&ticks)||!ticks))return 2;
    e::EcsWorld *world=e::ecs_create({1,1,2});e::EcsComponent component{};
    d::Database *db=nullptr;d::NativeSession *session=nullptr;counter_script script{};
    char error[256]{};bool ok=false;
    do{
        if(!world||e::ecs_register(world,counter.storage,&component)!=e::ECS_OK)break;
        const d::Binding binding{&counter,component};db=d::database_create(world,&binding,1,sizeof(Counter));
        if(!db)break;
        const auto module=counter_module();
        if(d::native_session_open(db,module,module.required_capabilities,&script,&session,error,sizeof(error))!=VNG_OK)break;
        constexpr uint64_t step_ns=16666667;
        uint32_t n=0;
        for(;n<ticks;++n)if(d::native_session_tick(session,step_ns)!=VNG_OK)break;
        if(n!=ticks){snprintf(error,sizeof(error),"%s",d::native_session_error(session));break;}
        const auto *actual=static_cast<const Counter *>(e::ecs_get_const(world,{script.entity.index,script.entity.generation},component));
        if(!actual||actual->value!=ticks)break;
        printf("Native C11 script: %u ticks, actual ECS counter=%u\n",ticks,actual->value);ok=true;
    }while(false);
    if(d::native_session_close(session)!=VNG_OK)ok=false;
    d::database_destroy(db);e::ecs_destroy(world);
    if(!ok)fprintf(stderr,"Native demonstration failed: %s\n",error);
    return ok?0:1;
}
