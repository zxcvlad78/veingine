#include "../benchmark_util.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace veingine::ecs;
namespace ex=veingine::examples;

static bool register_type(EcsWorld *w,EcsStorage storage,bool tag,EcsComponent *id){
    return ecs_register(w,{tag?0:sizeof(uint32_t),tag?1:alignof(uint32_t),storage},id)==ECS_OK;
}
static bool verify(EcsWorld *w,const EcsEntity *entities,uint32_t count,EcsComponent payload,
                   EcsComponent present,EcsComponent absent,EcsComponent dense_guard,EcsComponent sparse_guard,
                   uint32_t expected,uint64_t *checksum){
    uint64_t sum=0;
    for(uint32_t i=0;i<count;++i){
        const auto e=entities[i];
        const auto *p=static_cast<const uint32_t *>(ecs_get_const(w,e,payload));
        const auto *state=static_cast<const uint32_t *>(ecs_get_const(w,e,present));
        if(!p||*p!=i+1||!state||*state!=expected||ecs_has(w,e,absent)||
           !ecs_has(w,e,dense_guard)||!ecs_has(w,e,sparse_guard))return false;
        sum+=*p;
    }
    *checksum=sum;return true;
}
static bool benchmark(uint32_t count,uint32_t types,uint32_t rounds,uint32_t active){
    auto *w=ecs_create({count+1,types,8});
    auto *entities=static_cast<EcsEntity *>(malloc(size_t(count)*sizeof(EcsEntity)));
    auto *out=static_cast<double *>(malloc(size_t(rounds)*sizeof(double)));
    if(!w||!entities||!out){ecs_destroy(w);free(entities);free(out);return false;}
    EcsComponent payload{},old{},next{},dense_guard{},sparse_guard{},foreign_guard{};
    bool ok=register_type(w,ECS_ARCHETYPE,false,&payload)&&register_type(w,ECS_SPARSE,false,&old)&&
        register_type(w,ECS_ARCHETYPE,false,&next)&&register_type(w,ECS_ARCHETYPE,true,&dense_guard)&&
        register_type(w,ECS_SPARSE,true,&sparse_guard)&&register_type(w,ECS_SPARSE,true,&foreign_guard);
    const uint32_t old_value=11,next_value=29;
    ok=ok&&ecs_require(w,dense_guard,payload)==ECS_OK&&ecs_require(w,sparse_guard,payload)==ECS_OK&&
        ecs_require(w,foreign_guard,old,&old_value)==ECS_OK;
    for(uint32_t i=6;ok&&i<types;++i){
        EcsComponent id{};
        const bool populated=i-6<active;
        ok=register_type(w,populated||i%2==0?ECS_SPARSE:ECS_ARCHETYPE,true,&id)&&
           ((!populated&&i%8!=0)||ecs_require(w,id,old,&old_value)==ECS_OK);
    }
    const EcsComponent source[]{payload,old,dense_guard,sparse_guard},target[]{payload,next,dense_guard,sparse_guard};
    const void *values[]{nullptr,&old_value,nullptr,nullptr};
    EcsEntity foreign{};
    ok=ok&&ecs_spawn(w,{&foreign_guard,1},&foreign)==ECS_OK;
    for(uint32_t i=0;ok&&i<active;++i)
        ok=ecs_add(w,foreign,6+i,nullptr)==ECS_OK;
    ok=ok&&ecs_reserve(w,{source,4},count)==ECS_OK&&
        ecs_reserve(w,{target,4},count)==ECS_OK&&ecs_spawn_many_values(w,{source,4},values,count,entities)==ECS_OK;
    for(uint32_t i=0;ok&&i<count;++i){
        const uint32_t value=i+1;
        ok=ecs_set(w,entities[i],payload,&value)==ECS_OK;
    }
    size_t reserved=0;uint64_t checksum=0;
    constexpr uint32_t warmup=2;
    for(uint32_t r=0;ok&&r<rounds+warmup;++r){
        uint64_t start{},elapsed{};
        ok=ex::monotonic_ns(&start);
        for(uint32_t i=0;ok&&i<count;++i)
            ok=ecs_exchange(w,entities[i],{&old,1},next,&next_value)==ECS_OK;
        ok=ok&&ex::elapsed_ns(start,&elapsed);
        const uint64_t forward=elapsed;
        ok=ok&&verify(w,entities,count,payload,next,old,dense_guard,sparse_guard,next_value,&checksum);
        ok=ok&&ex::monotonic_ns(&start);
        for(uint32_t i=0;ok&&i<count;++i)
            ok=ecs_exchange(w,entities[i],{&next,1},old,&old_value)==ECS_OK;
        ok=ok&&ex::elapsed_ns(start,&elapsed);
        if(ok&&r>=warmup)out[r-warmup]=double(forward+elapsed)/1e6;
        ok=ok&&verify(w,entities,count,payload,old,next,dense_guard,sparse_guard,old_value,&checksum);
        const auto *untouched=static_cast<const uint32_t *>(ecs_get_const(w,foreign,old));
        ok=ok&&untouched&&*untouched==old_value&&ecs_has(w,foreign,foreign_guard)&&
            ecs_entity_count(w)==count+1&&checksum==uint64_t(count)*(count+1)/2;
        for(uint32_t i=0;ok&&i<active;++i)ok=ecs_has(w,foreign,6+i);
        const size_t bytes=ecs_stats(w).allocated_bytes;
        if(!r)reserved=bytes;
        else ok=ok&&reserved==bytes;
    }
    if(ok){
        qsort(out,rounds,sizeof(*out),ex::compare_samples<double>);
        printf("ECS exchange %u types, %u active foreign pools, %u entities, %u rounds: p50 %.6f ms p95 %.6f ms, bytes %zu, checksum %llu\n",
            types,active,count,rounds,out[ex::percentile_index(rounds,50)],out[ex::percentile_index(rounds,95)],reserved,
            (unsigned long long)checksum);
    }
    ecs_destroy(w);free(entities);free(out);return ok;
}
int main(int argc,char **argv){
    uint32_t count=100000,types=1024,rounds=7,active=0;
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--entities")&&i+1<argc){
            if(!ex::bounded_decimal(argv[++i],1000000,&count))return 2;
        }else if(!strcmp(argv[i],"--types")&&i+1<argc){
            if(!ex::bounded_decimal(argv[++i],16384,&types))return 2;
        }else if(!strcmp(argv[i],"--rounds")&&i+1<argc){
            if(!ex::bounded_decimal(argv[++i],64,&rounds))return 2;
        }else if(!strcmp(argv[i],"--active-sparse")&&i+1<argc){
            if(!ex::bounded_decimal(argv[++i],16384,&active))return 2;
        }else return 2;
    }
    if(!count||types<6||!rounds||active>types-6)return 2;
    return benchmark(count,types,rounds,active)?0:1;
}
