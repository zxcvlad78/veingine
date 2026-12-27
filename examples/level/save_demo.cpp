#include "veingine/level/document.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "../benchmark_util.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace l=veingine::level;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace ex=veingine::examples;
namespace {
constexpr s::Property field{"value","Value",s::PropertyType::u32,0,0};
constexpr uint32_t initial=17;
constexpr uint32_t rounds=3,warmup=1;
struct Fixture {
    l::Document *doc;
    s::Schema *schemas;
    char (*keys)[24];
    e::EcsComponent *foreign_ids;
    uint32_t types,count,foreign;
    bool dense;
    char dir[64],path[128];
};
bool setup(Fixture &f,uint32_t types,uint32_t count,uint32_t foreign,bool dense){
    f.types=types;f.count=count;f.foreign=foreign;f.dense=dense;
    f.schemas=types?static_cast<s::Schema *>(calloc(types,sizeof(*f.schemas))):nullptr;
    f.keys=types?static_cast<char (*)[24]>(calloc(types,sizeof(*f.keys))):nullptr;
    f.foreign_ids=foreign?static_cast<e::EcsComponent *>(malloc(size_t(foreign)*sizeof(*f.foreign_ids))):nullptr;
    if((types&&(!f.schemas||!f.keys))||(foreign&&!f.foreign_ids))return false;
    for(uint32_t i=0;i<types;++i){
        snprintf(f.keys[i],sizeof(f.keys[i]),"schema_%08u",types-1-i);
        f.schemas[i]={f.keys[i],f.keys[i],&field,&initial,
            {sizeof(uint32_t),alignof(uint32_t),i==0?e::ECS_ARCHETYPE:e::ECS_SPARSE},1,i==types-1};
    }
    f.doc=l::document_create(count,0,foreign?1:0,foreign,1,f.schemas,types);
    if(!f.doc)return false;
    const uint32_t builtins=l::document_schema_count(f.doc)-types;
    for(uint32_t i=0;i<count;++i){
        l::Object o{};
        strcpy(o.name,"Authored object");
        if(i%2==0)strcpy(o.mesh,"meshes/test.mesh");
        o.parent=i%2?i:0;o.transform.translation.x=float(i%100);
        l::ObjectId id{};
        if(!l::document_add(f.doc,o,&id)||id!=uint64_t(i)+1)return false;
        if(dense){
            for(uint32_t j=0;j+1<types;++j)
                if(!l::document_component_add(f.doc,id,builtins+j))return false;
        }else{
            if(types>1&&!l::document_component_add(f.doc,id,builtins))return false;
            if(types>2&&i%2==0&&!l::document_component_add(f.doc,id,builtins+1))return false;
        }
        if(types>1){
            char value[24]{};
            snprintf(value,sizeof(value),"%u",i+101);
            if(!l::document_property_set(f.doc,id,builtins,0,value))return false;
        }
    }
    auto *w=l::document_world(f.doc);
    for(uint32_t i=0;i<foreign;++i)if(e::ecs_register(w,{0,1,e::ECS_SPARSE},f.foreign_ids+i)!=e::ECS_OK)return false;
    if(foreign){
        e::EcsEntity runtime{},authored{};
        if(e::ecs_spawn(w,{f.foreign_ids,foreign},&runtime)!=e::ECS_OK||
           !l::document_entity(f.doc,1,&authored)||e::ecs_add(w,authored,f.foreign_ids[0],nullptr)!=e::ECS_OK)return false;
    }
    strcpy(f.dir,"/tmp/veingine-level-bench-XXXXXX");
    if(!mkdtemp(f.dir)){f.dir[0]=0;return false;}
    snprintf(f.path,sizeof(f.path),"%s/level.vng",f.dir);
    return true;
}
void release(Fixture &f){
    l::document_destroy(f.doc);free(f.schemas);free(f.keys);free(f.foreign_ids);
    if(*f.path)unlink(f.path);
    if(*f.dir)rmdir(f.dir);
}
bool digest(const char *path,uint64_t &hash,size_t &bytes){
    auto *file=fopen(path,"rb");if(!file)return false;
    uint8_t block[16384];size_t n{};
    hash=14695981039346656037ull;bytes=0;
    while((n=fread(block,1,sizeof(block),file))){
        for(size_t i=0;i<n;++i)hash=(hash^block[i])*1099511628211ull;
        bytes+=n;
    }
    const bool ok=!ferror(file);
    return fclose(file)==0&&ok;
}
bool verify(Fixture &f){
    if(l::document_count(f.doc)!=f.count)return false;
    auto *w=l::document_world(f.doc);
    if(e::ecs_entity_count(w)!=f.count)return false; // Runtime-only entity was not saved.
    const uint32_t builtins=l::document_schema_count(f.doc)-f.types;
    e::EcsComponent first{},second{},required{};
    if(f.types&&!l::document_component_id(f.doc,builtins+f.types-1,&required))return false;
    if(f.types>1&&!l::document_component_id(f.doc,builtins,&first))return false;
    if(f.types>2&&!l::document_component_id(f.doc,builtins+1,&second))return false;
    for(uint32_t i=0;i<f.count;++i){
        const uint64_t id=uint64_t(i)+1;l::Object o{};e::EcsEntity entity{};
        if(!l::document_get(f.doc,id,&o)||!l::document_entity(f.doc,id,&entity)||o.parent!=(i%2?i:0)||
           o.transform.translation.x!=float(i%100)||strcmp(o.name,"Authored object")||
           strcmp(o.mesh,i%2?"":"meshes/test.mesh"))return false;
        if(f.types){
            const auto *v=static_cast<const uint32_t *>(e::ecs_get_const(w,entity,required));
            if(!v||*v!=initial)return false;
        }
        if(f.types>1){
            const auto *v=static_cast<const uint32_t *>(e::ecs_get_const(w,entity,first));
            if(!v||*v!=i+101)return false;
        }
        if(f.types>2&&e::ecs_has(w,entity,second)!=(f.dense||i%2==0))return false;
        if(f.dense)for(uint32_t j=1;j+1<f.types;++j){
            e::EcsComponent native{};
            if(!l::document_component_id(f.doc,builtins+j,&native))return false;
            const auto *v=static_cast<const uint32_t *>(e::ecs_get_const(w,entity,native));
            if(!v||*v!=initial)return false;
        }
        if(f.foreign&&e::ecs_has(w,entity,f.foreign_ids[0]))return false;
    }
    return true;
}
bool run_save(Fixture &f){
    double save[rounds]{};uint64_t target{};size_t bytes{};
    auto *w=l::document_world(f.doc);
    const auto stats=e::ecs_stats(w);
    const auto revision=l::document_revision(f.doc);
    for(uint32_t r=0;r<rounds+warmup;++r){
        uint64_t t{},elapsed{},hash{};size_t len{};
        if(!ex::monotonic_ns(&t)||!l::document_save(f.doc,f.path)||!ex::elapsed_ns(t,&elapsed)||
           !digest(f.path,hash,len)||(r&&(hash!=target||len!=bytes)))return false;
        if(r>=warmup)save[r-warmup]=double(elapsed)/1e6;
        target=hash;bytes=len;
    }
    if(l::document_revision(f.doc)!=revision||e::ecs_stats(w).allocated_bytes!=stats.allocated_bytes||
       e::ecs_entity_count(w)!=stats.entities||!l::document_load(f.doc,f.path)||!verify(f))return false;
    // Exact roundtrip after runtime-only state is gone.
    uint64_t hash{};size_t len{};
    if(!l::document_save(f.doc,f.path)||!digest(f.path,hash,len)||hash!=target||len!=bytes)return false;
    qsort(save,rounds,sizeof(*save),ex::compare_samples<double>);
    printf("Level V3 %u custom %u rows %u foreign dense %u: save p50 %.6f ms p95 %.6f ms, bytes %zu, digest %016llx, world bytes %zu\n",
           f.types,f.count,f.foreign,uint32_t(f.dense),save[ex::percentile_index(rounds,50)],save[ex::percentile_index(rounds,95)],bytes,(unsigned long long)target,stats.allocated_bytes);
    return true;
}
bool run_load(Fixture &f){
    double load[rounds]{};uint64_t target{};size_t bytes{};
    if(!l::document_save(f.doc,f.path)||!digest(f.path,target,bytes))return false;
    size_t expected_world{};
    for(uint32_t r=0;r<rounds+warmup;++r){
        uint64_t t{},elapsed{};
        if(!ex::monotonic_ns(&t)||!l::document_load(f.doc,f.path)||!ex::elapsed_ns(t,&elapsed))return false;
        if(r>=warmup)load[r-warmup]=double(elapsed)/1e6;
        if(!verify(f))return false;
        const size_t world=e::ecs_stats(l::document_world(f.doc)).allocated_bytes;
        if(r&&world!=expected_world)return false;
        expected_world=world;
    }
    uint64_t hash{};size_t len{};
    if(!l::document_save(f.doc,f.path)||!digest(f.path,hash,len)||hash!=target||len!=bytes)return false;
    qsort(load,rounds,sizeof(*load),ex::compare_samples<double>);
    printf("Level V3 load %u custom %u rows %u foreign dense %u: load p50 %.6f ms p95 %.6f ms, bytes %zu, digest %016llx, world bytes %zu\n",
           f.types,f.count,f.foreign,uint32_t(f.dense),load[ex::percentile_index(rounds,50)],load[ex::percentile_index(rounds,95)],bytes,(unsigned long long)target,expected_world);
    return true;
}
}
int main(int argc,char **argv){
    uint32_t types{},count{},foreign{},dense{};
    if((argc!=4&&argc!=5&&argc!=6)||!ex::bounded_decimal(argv[1],4096,&types)||!ex::bounded_decimal(argv[2],100000,&count)||
       !ex::bounded_decimal(argv[3],4096,&foreign)||(argc>=5&&!ex::bounded_decimal(argv[4],1,&dense))||(argc==6&&strcmp(argv[5],"load"))||!count)return 2;
    Fixture f{};const bool ok=setup(f,types,count,foreign,dense!=0)&&(argc==6?run_load(f):run_save(f));release(f);
    if(!ok)fputs("Level benchmark failed\n",stderr);
    return ok?0:1;
}
