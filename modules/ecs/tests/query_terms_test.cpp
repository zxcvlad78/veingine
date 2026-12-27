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
#define CHECK(x) do { if(!(x)){fprintf(stderr,"query terms:%d: %s\n",__LINE__,#x);exit(1);} } while(0)
constexpr uint32_t tags=68;
struct Fixture {
    EcsWorld *w;
    EcsEntity *rows;
    uint32_t count;
    EcsComponent value,dense[tags],sparse[4],absent[tags],hidden[3];
};
EcsComponent component(EcsWorld *w,size_t size,EcsStorage storage){
    EcsComponent c{};CHECK(ecs_register(w,{size,size?alignof(uint32_t):1,storage},&c)==ECS_OK);return c;
}
Fixture create(uint32_t count){
    Fixture f{};f.count=count;f.w=ecs_create({count,2*tags+8,4});
    f.rows=static_cast<EcsEntity *>(malloc(size_t(count)*sizeof(EcsEntity)));CHECK(f.w&&f.rows);
    f.value=component(f.w,sizeof(uint32_t),ECS_ARCHETYPE);
    for(auto &c:f.dense)c=component(f.w,0,ECS_ARCHETYPE);
    for(auto &c:f.sparse)c=component(f.w,sizeof(uint32_t),ECS_SPARSE);
    for(auto &c:f.absent)c=component(f.w,0,ECS_ARCHETYPE);
    for(auto &c:f.hidden)c=component(f.w,0,ECS_SPARSE);
    EcsComponent spawn[tags+1]{f.value};for(uint32_t i=0;i<tags;++i)spawn[i+1]=f.dense[i];
    CHECK(ecs_spawn_many(f.w,{spawn,tags+1},count,f.rows)==ECS_OK);
    for(uint32_t i=0;i<count;++i){
        CHECK(ecs_set(f.w,f.rows[i],f.value,&i)==ECS_OK);
        for(uint32_t j=0;j<4;++j)if(i%(j+2)!=0)CHECK(ecs_add(f.w,f.rows[i],f.sparse[j],&i)==ECS_OK);
        for(uint32_t j=0;j<3;++j)if(i%(j+5)==0)CHECK(ecs_add(f.w,f.rows[i],f.hidden[j],nullptr)==ECS_OK);
    }
    return f;
}
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
struct Terms {EcsComponent required[tags+5],excluded[tags+3];uint32_t nr,ne,sr,se;};
Terms terms(const Fixture &f,uint32_t dense,uint32_t sparse,uint32_t excluded,uint32_t hidden){
    Terms t{};t.required[t.nr++]=f.value;t.sr=sparse;t.se=hidden;
    for(uint32_t i=0;i<dense;++i)t.required[t.nr++]=f.dense[i];
    for(uint32_t i=0;i<sparse;++i)t.required[t.nr++]=f.sparse[i];
    for(uint32_t i=0;i<excluded;++i)t.excluded[t.ne++]=f.absent[i];
    for(uint32_t i=0;i<hidden;++i)t.excluded[t.ne++]=f.hidden[i];
    return t;
}
bool selected(const Terms &t,uint32_t i){
    for(uint32_t j=0;j<t.sr;++j)if(i%(j+2)==0)return false;
    for(uint32_t j=0;j<t.se;++j)if(i%(j+5)==0)return false;
    return true;
}
uint64_t verify(Fixture &f,const Terms &t,uint32_t &rows){
    EcsQuery q{};EcsBatch b{};CHECK(ecs_query_begin(f.w,{t.required,t.nr},{t.excluded,t.ne},&q)==ECS_OK);
    uint32_t expected=0;uint64_t digest=0;rows=0;EcsStatus status{};
    while((status=ecs_query_next(&q,&b))==ECS_OK){
        size_t stride{};const auto *values=static_cast<const uint32_t *>(ecs_batch_column_const(&b,f.value,&stride));
        CHECK(values&&stride==sizeof(uint32_t));
        if(t.sr)CHECK(b.count==1&&*static_cast<const uint32_t *>(ecs_batch_column_const(&b,f.sparse[t.sr-1],nullptr))==*values);
        for(uint32_t i=0;i<b.count;++i){
            while(expected<f.count&&!selected(t,expected))++expected;
            CHECK(expected<f.count&&b.entities[i]==f.rows[expected]&&values[i]==expected);
            digest+=uint64_t(b.entities[i].index)+values[i];++expected;++rows;
        }
    }
    CHECK(status==ECS_END);while(expected<f.count&&!selected(t,expected))++expected;
    CHECK(expected==f.count);return digest;
}
uint64_t scan(Fixture &f,const Terms &t,uint32_t &rows){
    EcsQuery q{};EcsBatch b{};CHECK(ecs_query_begin(f.w,{t.required,t.nr},{t.excluded,t.ne},&q)==ECS_OK);
    uint64_t digest=0;rows=0;EcsStatus status{};
    while((status=ecs_query_next(&q,&b))==ECS_OK){
        const auto *v=static_cast<const uint32_t *>(ecs_batch_column_const(&b,f.value,nullptr));CHECK(v);
        for(uint32_t i=0;i<b.count;++i)digest+=uint64_t(b.entities[i].index)+v[i];
        rows+=b.count;
    }
    CHECK(status==ECS_END);return digest;
}
void lifetime(Fixture &f){
    auto t=terms(f,29,2,30,2);EcsQuery q{};EcsBatch b{};
    CHECK(ecs_query_begin(f.w,{t.required,t.nr},{t.excluded,t.ne},&q)==ECS_OK);
#ifdef VEINGINE_ECS_CHECK_ACCESS
    EcsAccess access[2*tags+8];uint32_t count=0;
    for(uint32_t i=0;i<t.nr;++i)access[count++]={t.required[i],EcsAccessMode::Read};
    for(uint32_t i=0;i<t.ne;++i)access[count++]={t.excluded[i],EcsAccessMode::Read};
    EcsAccessScope scope{};
    CHECK(ecs_lock_structure(f.w)&&ecs_access_begin(&scope,f.w,access,count-1));
    CHECK(ecs_query_next(&q,&b)==ECS_INVALID&&!b.count&&!ecs_access_end(&scope));
    CHECK(ecs_access_begin(&scope,f.w,access,count));
    CHECK(ecs_query_next(&q,&b)==ECS_OK&&b.count==1&&ecs_batch_column_const(&b,f.value,nullptr)&&ecs_access_end(&scope));
    ecs_unlock_structure(f.w);
#else
    CHECK(ecs_query_next(&q,&b)==ECS_OK&&b.count==1);
#endif
    CHECK(ecs_remove(f.w,f.rows[0],f.hidden[0])==ECS_OK);
    CHECK(ecs_query_next(&q,&b)==ECS_STALE&&!b.count);
}
void exercise(uint32_t count,bool bench){
    auto f=create(count);const auto bytes=ecs_stats(f.w).allocated_bytes;
    const uint32_t shapes[][4]{{0,0,0,0},{0,1,0,0},{0,2,0,1},{29,2,30,2},{60,3,62,2},{61,3,63,2},{68,3,68,2},{0,0,0,1},{0,0,62,2},{0,0,63,2},{30,4,30,2},{30,3,30,3},{68,4,68,3}};
    for(const auto &shape:shapes){
        auto t=terms(f,shape[0],shape[1],shape[2],shape[3]);uint32_t rows{};
        const auto digest=verify(f,t,rows);
        const uint32_t repeats=bench?12:1;
        uint64_t times[12]{};
        for(uint32_t i=0;i<repeats;++i){
            uint32_t actual{};const auto start=clock_ns();auto d=scan(f,t,actual);times[i]=clock_ns()-start;
            CHECK(actual==rows&&d==digest);
        }
        // Tiny insertion sort only for timed fixture sample summaries.
        for(uint32_t i=1;i<repeats;++i){uint64_t v=times[i];uint32_t j=i;while(j&&times[j-1]>v){times[j]=times[j-1];--j;}times[j]=v;}
        printf("%u terms %u/%u sparse %u/%u rows %u digest %llu p50 %.3f ms\n",count,t.nr,t.ne,t.sr,t.se,rows,
               static_cast<unsigned long long>(digest),double(times[repeats/2])/1e6);
    }
    CHECK(ecs_stats(f.w).allocated_bytes==bytes);
    printf("world bytes %zu cursor bytes %zu\n",bytes,sizeof(EcsQuery));
    lifetime(f);
    ecs_destroy(f.w);free(f.rows);
}
}
int main(int argc,char **){
    exercise(513,false);if(argc>1)exercise(100000,true);
}
