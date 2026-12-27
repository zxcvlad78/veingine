#include "veingine/ecsdb/snapshot.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include "../benchmark_util.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
namespace ex=veingine::examples;
namespace {
constexpr uint32_t max_types=4096,max_entities=1000000,max_present=256;
constexpr uint32_t rounds=3,warmup=1;
constexpr s::Property field{"value","Value",s::PropertyType::u32,0,0};
struct Fixture {
    e::EcsWorld *world;
    d::Database *db;
    d::Draft *draft;
    s::Schema *schemas;
    d::Binding *bindings;
    char (*keys)[24];
    e::EcsEntity *entities;
    d::SnapshotEntity *rows;
    e::EcsComponent *ids,*foreign_ids;
    uint8_t *wire;
    size_t capacity;
    e::EcsEntity foreign_entity;
};
struct Check {uint32_t types,count,present,seen;};
bool verify(uint64_t id,d::Draft *draft,void *user){
    auto &c=*static_cast<Check *>(user);
    if(id!=uint64_t(c.seen+1)||c.seen>=c.count)return false;
    for(uint32_t j=0;j<c.present;++j){
        const auto *v=static_cast<const uint32_t *>(d::draft_value(draft,c.types-1-j));
        if(!v||*v!=c.seen*c.present+j)return false;
    }
    ++c.seen;return true;
}
bool setup(Fixture &f,uint32_t types,uint32_t count,uint32_t present,uint32_t foreign){
    f.world=e::ecs_create({count+1,types+foreign+1,4});
    f.schemas=static_cast<s::Schema *>(calloc(types,sizeof(*f.schemas)));
    f.bindings=static_cast<d::Binding *>(calloc(types,sizeof(*f.bindings)));
    f.keys=static_cast<char (*)[24]>(calloc(types,sizeof(*f.keys)));
    f.entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(*f.entities)));
    f.rows=static_cast<d::SnapshotEntity *>(malloc(size_t(count)*sizeof(*f.rows)));
    f.ids=static_cast<e::EcsComponent *>(malloc(size_t(present+1)*sizeof(*f.ids)));
    f.foreign_ids=foreign?static_cast<e::EcsComponent *>(malloc(size_t(foreign)*sizeof(*f.foreign_ids))):nullptr;
    // Exact entity envelope for this authored fixture (4-byte fields).
    const size_t row_bytes=28+8*size_t(present);
    if(size_t(count)>(SIZE_MAX-40)/row_bytes)return false;
    f.capacity=40+size_t(count)*row_bytes;
    f.wire=static_cast<uint8_t *>(malloc(f.capacity));
    if(!f.world||!f.schemas||!f.bindings||!f.keys||!f.entities||!f.rows||!f.ids||(foreign&&!f.foreign_ids)||!f.wire)return false;
    for(uint32_t i=0;i<types;++i){
        snprintf(f.keys[i],sizeof(f.keys[i]),"schema_%08u",types-1-i);
        f.schemas[i]={f.keys[i],f.keys[i],&field,nullptr,
                      {sizeof(uint32_t),alignof(uint32_t),i%2?e::ECS_SPARSE:e::ECS_ARCHETYPE},1,false};
        e::EcsComponent id{};
        if(e::ecs_register(f.world,f.schemas[i].storage,&id)!=e::ECS_OK||id!=i)return false;
        f.bindings[i]={&f.schemas[i],id};
    }
    e::EcsComponent runtime{};
    if(e::ecs_register(f.world,{0,1,e::ECS_ARCHETYPE},&runtime)!=e::ECS_OK)return false;
    f.db=d::database_create(f.world,f.bindings,types,size_t(types)*sizeof(uint32_t));
    if(!f.db)return false;
    for(uint32_t i=0;i<present;++i)f.ids[i]=i;
    f.ids[present]=runtime;
    for(uint32_t i=0;i<foreign;++i)
        if(e::ecs_register(f.world,{0,1,e::ECS_SPARSE},f.foreign_ids+i)!=e::ECS_OK)return false;
    if(e::ecs_spawn(f.world,{f.foreign_ids,foreign},&f.foreign_entity)!=e::ECS_OK||
       e::ecs_spawn_many(f.world,{f.ids,present+1},count,f.entities)!=e::ECS_OK)return false;
    for(uint32_t i=0;i<count;++i){
        f.rows[i]={uint64_t(i)+1,f.entities[i]};
        for(uint32_t j=0;j<present;++j){
            const uint32_t value=i*present+j;
            if(e::ecs_set(f.world,f.entities[i],j,&value)!=e::ECS_OK)return false;
        }
    }
    f.draft=d::draft_create(f.db);
    return f.draft!=nullptr;
}
void release(Fixture &f){
    d::draft_destroy(f.draft);d::database_destroy(f.db);e::ecs_destroy(f.world);
    free(f.schemas);free(f.bindings);free(f.keys);free(f.entities);free(f.rows);free(f.ids);free(f.foreign_ids);free(f.wire);
}
bool measure(Fixture &f,uint32_t types,uint32_t count,uint32_t present,uint32_t foreign){
    const size_t bytes=e::ecs_stats(f.world).allocated_bytes;
    double samples[rounds]{};uint64_t expected=0;
    for(uint32_t r=0;r<rounds+warmup;++r){
        size_t written=0;uint64_t start{},elapsed{};
        if(!ex::monotonic_ns(&start)||d::snapshot_encode(f.db,17,42,f.rows,count,f.wire,f.capacity,&written)!=d::SNAPSHOT_OK||
           !ex::elapsed_ns(start,&elapsed)||written!=f.capacity)return false;
        if(r>=warmup)samples[r-warmup]=double(elapsed)/1e6;
        uint64_t digest=14695981039346656037ull;
        for(size_t j=0;j<written;++j)digest=(digest^f.wire[j])*1099511628211ull;
        if(r&&digest!=expected)return false;
        expected=digest;
    }
    Check check{types,count,present,0};
    if(d::snapshot_visit(f.draft,f.wire,f.capacity,17,count,verify,&check,nullptr)!=d::SNAPSHOT_OK||
       check.seen!=count||e::ecs_stats(f.world).allocated_bytes!=bytes)return false;
    for(uint32_t i=0;i<foreign;++i)if(!e::ecs_has(f.world,f.foreign_entity,f.foreign_ids[i]))return false;
    qsort(samples,rounds,sizeof(*samples),ex::compare_samples<double>);
    printf("ECSDB snapshot %u schemas, %u actual mixed entities, %u present +%u foreign, p50 %.6f ms p95 %.6f ms, bytes %zu, digest %016llx, world bytes %zu\n",
           types,count,present,foreign,samples[ex::percentile_index(rounds,50)],samples[ex::percentile_index(rounds,95)],
           f.capacity,(unsigned long long)expected,bytes);
    return true;
}
}
int main(int argc,char **argv){
    uint32_t types=1024,count=100000,present=4,foreign=0;
    if(argc!=1&&(argc!=5||!ex::bounded_decimal(argv[1],max_types,&types)||!ex::bounded_decimal(argv[2],max_entities,&count)||
       !ex::bounded_decimal(argv[3],max_present,&present)||!ex::bounded_decimal(argv[4],max_types,&foreign)))return 2;
    if(!types||!count||present>types)return 2;
    Fixture fixture{};
    const bool ok=setup(fixture,types,count,present,foreign)&&measure(fixture,types,count,present,foreign);
    release(fixture);
    if(!ok)fputs("ECSDB snapshot benchmark failed\n",stderr);
    return ok?0:1;
}
