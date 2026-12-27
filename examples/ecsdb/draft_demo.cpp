#include "veingine/ecsdb/snapshot.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include "../benchmark_util.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
namespace ex=veingine::examples;
namespace {
constexpr uint32_t rounds=3,warmup=1;
constexpr s::Property field{"value","Value",s::PropertyType::u32,0,0};
struct Fixture {
    e::EcsWorld *w;
    d::Database *db;
    d::Draft *draft;
    s::Schema *schemas;
    d::Binding *bindings;
    char (*keys)[24];
    d::SnapshotEntity *rows;
    e::EcsEntity *spawned;
    uint8_t *wire;
    size_t bytes;
    uint32_t types,present,count,seen;
    bool spawn;
};
bool populate(d::Draft *draft,const d::SnapshotEntity &row,void *opaque){
    const auto &f=*static_cast<Fixture *>(opaque);
    for(uint32_t j=0;j<f.present;++j){
        // Supply in native ID order, deliberately reversed from canonical schema order.
        const uint32_t value=uint32_t(row.id-1)*f.present+j;
        if(!d::draft_set_native(draft,f.types-1-j,&value))return false;
    }
    return true;
}
bool visit(uint64_t id,d::Draft *draft,void *opaque){
    auto &f=*static_cast<Fixture *>(opaque);
    if(f.seen>=f.count||id!=uint64_t(f.seen)+1)return false;
    for(uint32_t j=0;j<f.present;++j){
        const auto *v=static_cast<const uint32_t *>(d::draft_value(draft,f.types-1-j));
        if(!v||*v!=f.seen*f.present+j)return false;
    }
    if(f.spawn&&d::draft_spawn(draft,f.spawned+f.seen)!=e::ECS_OK)return false;
    ++f.seen;return true;
}
bool setup(Fixture &f,uint32_t types,uint32_t count,uint32_t present){
    f.types=types;f.count=count;f.present=present;
    f.w=e::ecs_create({count,types,4});
    f.schemas=static_cast<s::Schema *>(calloc(types,sizeof(*f.schemas)));
    f.bindings=static_cast<d::Binding *>(calloc(types,sizeof(*f.bindings)));
    f.keys=static_cast<char (*)[24]>(calloc(types,sizeof(*f.keys)));
    f.rows=static_cast<d::SnapshotEntity *>(calloc(count,sizeof(*f.rows)));
    f.spawned=static_cast<e::EcsEntity *>(calloc(count,sizeof(*f.spawned)));
    const size_t row=28+8*size_t(present);
    if(size_t(count)>(SIZE_MAX-40)/row)return false;
    f.bytes=40+size_t(count)*row;
    f.wire=static_cast<uint8_t *>(malloc(f.bytes));
    if(!f.w||!f.schemas||!f.bindings||!f.keys||!f.rows||!f.spawned||!f.wire)return false;
    for(uint32_t i=0;i<types;++i){
        snprintf(f.keys[i],sizeof(f.keys[i]),"schema_%08u",types-1-i);
        f.schemas[i]={f.keys[i],f.keys[i],&field,nullptr,
            {sizeof(uint32_t),alignof(uint32_t),i%2?e::ECS_SPARSE:e::ECS_ARCHETYPE},1,false};
        e::EcsComponent id{};
        if(e::ecs_register(f.w,f.schemas[i].storage,&id)!=e::ECS_OK||id!=i)return false;
        f.bindings[i]={&f.schemas[i],id};
    }
    f.db=d::database_create(f.w,f.bindings,types,size_t(types)*sizeof(uint32_t));
    f.draft=d::draft_create(f.db);
    for(uint32_t i=0;i<count;++i)f.rows[i].id=uint64_t(i)+1;
    return f.draft&&populate(f.draft,f.rows[0],&f)&&d::draft_reserve_with(f.draft,{},count)==e::ECS_OK;
}
void release(Fixture &f){
    d::draft_destroy(f.draft);d::database_destroy(f.db);e::ecs_destroy(f.w);
    free(f.schemas);free(f.bindings);free(f.keys);free(f.rows);free(f.spawned);free(f.wire);
}
bool run(Fixture &f){
    double enc[rounds]{},dec[rounds]{},create[rounds]{};
    uint64_t expected{};
    for(uint32_t k=0;k<rounds+warmup;++k){
        uint64_t t{},elapsed{};size_t written{};
        if(!ex::monotonic_ns(&t)||d::snapshot_encode_drafts(f.draft,17,42,f.rows,f.count,populate,&f,f.wire,f.bytes,&written)!=d::SNAPSHOT_OK||
           !ex::elapsed_ns(t,&elapsed)||written!=f.bytes)return false;
        if(k>=warmup)enc[k-warmup]=double(elapsed)/1e6;
        uint64_t digest=14695981039346656037ull;
        for(size_t i=0;i<written;++i)digest=(digest^f.wire[i])*1099511628211ull;
        if(k&&digest!=expected)return false;
        expected=digest;
        f.seen=0;f.spawn=false;
        if(!ex::monotonic_ns(&t)||d::snapshot_visit(f.draft,f.wire,f.bytes,17,f.count,visit,&f,nullptr)!=d::SNAPSHOT_OK||
           !ex::elapsed_ns(t,&elapsed)||f.seen!=f.count)return false;
        if(k>=warmup)dec[k-warmup]=double(elapsed)/1e6;
        f.seen=0;f.spawn=true;
        if(!ex::monotonic_ns(&t)||d::snapshot_visit(f.draft,f.wire,f.bytes,17,f.count,visit,&f,nullptr)!=d::SNAPSHOT_OK||
           !ex::elapsed_ns(t,&elapsed)||f.seen!=f.count||e::ecs_entity_count(f.w)!=f.count)return false;
        if(k>=warmup)create[k-warmup]=double(elapsed)/1e6;
        for(uint32_t i=0;i<f.count;++i){
            for(uint32_t j=0;j<f.present;++j){
                const auto *v=static_cast<const uint32_t *>(e::ecs_get_const(f.w,f.spawned[i],j));
                if(!v||*v!=i*f.present+j)return false;
            }
            if(e::ecs_despawn(f.w,f.spawned[i])!=e::ECS_OK)return false;
        }
        if(e::ecs_entity_count(f.w))return false;
    }
    qsort(enc,rounds,sizeof(*enc),ex::compare_samples<double>);
    qsort(dec,rounds,sizeof(*dec),ex::compare_samples<double>);
    qsort(create,rounds,sizeof(*create),ex::compare_samples<double>);
    const uint32_t p50=ex::percentile_index(rounds,50),p95=ex::percentile_index(rounds,95);
    printf("Draft %u types, %u actual, %u rows: encode %.6f/%.6fms, visit %.6f/%.6fms, visit+spawn %.6f/%.6fms, bytes %zu, digest %016llx, world bytes %zu\n",
           f.types,f.present,f.count,enc[p50],enc[p95],dec[p50],dec[p95],create[p50],create[p95],f.bytes,
           (unsigned long long)expected,e::ecs_stats(f.w).allocated_bytes);
    return true;
}
}
int main(int argc,char **argv){
    uint32_t types{},count{},present{};
    if(argc!=4||!ex::bounded_decimal(argv[1],4096,&types)||!ex::bounded_decimal(argv[2],100000,&count)||
       !ex::bounded_decimal(argv[3],256,&present)||!types||!count||present>types)return 2;
    Fixture f{};const bool ok=setup(f,types,count,present)&&run(f);release(f);
    if(!ok)fputs("draft benchmark failed\n",stderr);
    return ok?0:1;
}
