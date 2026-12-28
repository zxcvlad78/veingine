#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/access.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
namespace {
using namespace veingine::ecs;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"empty exclusion:%d %s\n",__LINE__,#x);exit(1);}}while(0)
struct Fixture {EcsWorld *w{};EcsEntity *rows{};EcsComponent value{},driver{},excluded[6]{};uint32_t count{};};
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
EcsComponent reg(EcsWorld *w,size_t bytes,EcsStorage storage){EcsComponent c{};CHECK(ecs_register(w,{bytes,bytes?alignof(uint32_t):1,storage},&c)==ECS_OK);return c;}
Fixture create(uint32_t count){
    Fixture f{};f.count=count;f.w=ecs_create({count,8,2});CHECK(f.w);
    f.rows=static_cast<EcsEntity *>(malloc(size_t(count)*sizeof(EcsEntity)));CHECK(f.rows);
    f.value=reg(f.w,sizeof(uint32_t),ECS_ARCHETYPE);f.driver=reg(f.w,sizeof(uint32_t),ECS_SPARSE);
    for(auto &c:f.excluded)c=reg(f.w,0,ECS_SPARSE);
    CHECK(ecs_spawn_many(f.w,{&f.value,1},count,f.rows)==ECS_OK);
    for(uint32_t i=0;i<count;++i)CHECK(ecs_set(f.w,f.rows[i],f.value,&i)==ECS_OK);
    CHECK(ecs_reserve_sparse(f.w,f.excluded[1],count)==ECS_OK);
    CHECK(ecs_reserve_sparse_range(f.w,f.excluded[1],0,count)==ECS_OK);
    CHECK(ecs_add(f.w,f.rows[count/2],f.excluded[2],nullptr)==ECS_OK&&ecs_remove(f.w,f.rows[count/2],f.excluded[2])==ECS_OK);
    return f;
}
uint64_t scan(Fixture &f,uint32_t excluded,uint32_t expected_excluded,bool verify,uint32_t &batches){
    EcsQuery q{};EcsBatch b{};CHECK(ecs_query_begin(f.w,{&f.value,1},{f.excluded,excluded},&q)==ECS_OK);
    uint64_t sum=0;uint32_t visited=0,row=0;batches=0;EcsStatus status{};
    while((status=ecs_query_next(&q,&b))==ECS_OK){
        const auto *v=static_cast<const uint32_t *>(ecs_batch_column_const(&b,f.value,nullptr));CHECK(v);
        for(uint32_t i=0;i<b.count;++i){
            if(verify){
                while(row<expected_excluded)++row;
                CHECK(row<f.count&&v[i]==row&&b.entities[i]==f.rows[row]);++row;
            }
            sum+=v[i];
        }
        ++batches;visited+=b.count;
    }
    CHECK(status==ECS_END&&visited==f.count-expected_excluded);
    return sum;
}
void exercise(uint32_t count,bool bench){
    auto f=create(count);EcsQuery q{};EcsBatch b{};
    CHECK(ecs_query_begin(f.w,{&f.value,1},{f.excluded,6},&q)==ECS_OK);
#ifdef VEINGINE_ECS_CHECK_ACCESS
    EcsAccess access[7]{{f.value,EcsAccessMode::Read}};
    for(uint32_t i=0;i<6;++i)access[i+1]={f.excluded[i],EcsAccessMode::Read};
    EcsAccessScope scope{};CHECK(ecs_lock_structure(f.w)&&ecs_access_begin(&scope,f.w,access,6));
    CHECK(ecs_query_next(&q,&b)==ECS_INVALID&&!b.count&&!ecs_access_end(&scope));
    CHECK(ecs_access_begin(&scope,f.w,access,7));
    CHECK(ecs_query_next(&q,&b)==ECS_OK&&b.count==count&&ecs_access_end(&scope));ecs_unlock_structure(f.w);
#else
    CHECK(ecs_query_next(&q,&b)==ECS_OK&&b.count==count);
#endif
    CHECK(ecs_add(f.w,f.rows[0],f.excluded[3],nullptr)==ECS_OK);
    CHECK(ecs_query_next(&q,&b)==ECS_STALE&&!b.count);
    uint32_t batches{};CHECK(scan(f,6,1,true,batches)==uint64_t(count)*(count-1)/2&&batches==1);
    CHECK(ecs_remove(f.w,f.rows[0],f.excluded[3])==ECS_OK);
    // Keep sparse driver's declared mixed query backing/table singleton shape.
    uint32_t value=count/2;CHECK(ecs_add(f.w,f.rows[value],f.driver,&value)==ECS_OK);
    CHECK(ecs_query_begin(f.w,{&f.driver,1},{f.excluded,6},&q)==ECS_OK&&ecs_query_next(&q,&b)==ECS_OK&&b.count==1&&
        b.entities[0]==f.rows[value]&&*static_cast<const uint32_t *>(ecs_batch_column_const(&b,f.value,nullptr))==value);
    CHECK(ecs_query_next(&q,&b)==ECS_END);
    CHECK(ecs_remove(f.w,f.rows[value],f.driver)==ECS_OK);
    const auto bytes=ecs_stats(f.w).allocated_bytes;
    const uint32_t shapes[]{0,1,6};
    for(auto n:shapes){
        const auto digest=scan(f,n,0,true,batches);CHECK(batches==1&&digest==uint64_t(count)*(count-1)/2);
        if(bench){uint64_t t[20]{};for(auto &sample:t){const auto start=clock_ns();CHECK(scan(f,n,0,false,batches)==digest);sample=clock_ns()-start;}
            for(uint32_t i=1;i<20;++i){const auto x=t[i];uint32_t j=i;while(j&&t[j-1]>x){t[j]=t[j-1];--j;}t[j]=x;}
            printf("rows=%u empty=%u digest=%llu bytes=%zu p50_ms=%.3f p95_ms=%.3f\n",count,n,static_cast<unsigned long long>(digest),bytes,double(t[10])/1e6,double(t[18])/1e6);
        }
    }
    CHECK(ecs_stats(f.w).allocated_bytes==bytes);
    // Three actual excluded predicates; the empty ones must not alter fallback.
    for(uint32_t i=0;i<3;++i)CHECK(ecs_add(f.w,f.rows[i],f.excluded[i],nullptr)==ECS_OK);
    CHECK(scan(f,6,3,true,batches)==uint64_t(count)*(count-1)/2-3&&batches==1);
    ecs_destroy(f.w);free(f.rows);
}
}
int main(int argc,char **){exercise(127,false);if(argc>1)exercise(100000,true);}
