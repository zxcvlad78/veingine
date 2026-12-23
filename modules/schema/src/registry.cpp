#include "veingine/schema/registry.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::schema {
namespace {
struct IdEntry{ecs::EcsComponent id;uint32_t index;};
constexpr ecs::EcsComponent unbound=UINT32_MAX;
int key_compare(const void *a,const void *b){return strcmp(static_cast<const RegistryEntry *>(a)->binding.schema->key,static_cast<const RegistryEntry *>(b)->binding.schema->key);}
int id_compare(const void *a,const void *b){auto x=static_cast<const IdEntry *>(a)->id,y=static_cast<const IdEntry *>(b)->id;return x<y?-1:x>y;}
}
struct Registry{ecs::EcsWorld *world;RegistryEntry *entries;IdEntry *by_id;uint32_t count;size_t storage,alignment,bytes;uint64_t signature;};
namespace {
Registry *allocate(ecs::EcsWorld *w,uint32_t n){
    const size_t per=sizeof(RegistryEntry)+(w?sizeof(IdEntry):0);
    if(!n||size_t(n)>(SIZE_MAX-sizeof(Registry))/per)return nullptr;
    auto *r=static_cast<Registry *>(calloc(1,sizeof(Registry)));if(!r)return nullptr;
    r->entries=static_cast<RegistryEntry *>(calloc(n,sizeof(RegistryEntry)));r->world=w;r->count=n;r->alignment=sizeof(void *);
    r->by_id=w?static_cast<IdEntry *>(malloc(size_t(n)*sizeof(IdEntry))):nullptr;
    r->bytes=sizeof(Registry)+size_t(n)*per;
    if(!r->entries||(w&&!r->by_id)){registry_destroy(r);return nullptr;}
    return r;
}
bool prepare(Registry *r,size_t max_bytes,bool bound){
    for(uint32_t i=0;i<r->count;++i){
        auto &e=r->entries[i];const auto *s=e.binding.schema;
        if(!s||!schema_valid(*s)||(s->storage.size&&!s->property_count)||(bound&&!ecs::ecs_component_matches(r->world,e.binding.component,s->storage))||!schema_wire_size(*s,&e.wire_size))return false;
    }
    qsort(r->entries,r->count,sizeof(RegistryEntry),key_compare);
    uint64_t signature=schema_set_signature_begin(r->count);
    for(uint32_t i=0;i<r->count;++i){
        auto &e=r->entries[i];const auto &s=*e.binding.schema;
        if(i&&!strcmp(s.key,r->entries[i-1].binding.schema->key))return false;
        const size_t mask=s.storage.alignment-1;
        if(r->storage>SIZE_MAX-mask)return false;
        const size_t offset=(r->storage+mask)&~mask;
        if(offset>max_bytes||s.storage.size>max_bytes-offset)return false;
        e.native_offset=offset;r->storage=offset+s.storage.size;
        if(s.storage.alignment>r->alignment)r->alignment=s.storage.alignment;
        signature=schema_set_signature_add(signature,s);
    }
    r->signature=signature;return true;
}
bool index_bindings(Registry *r){
    for(uint32_t i=0;i<r->count;++i)r->by_id[i]={r->entries[i].binding.component,i};
    qsort(r->by_id,r->count,sizeof(IdEntry),id_compare);
    for(uint32_t i=1;i<r->count;++i)if(r->by_id[i-1].id==r->by_id[i].id)return false;
    return true;
}
}
Registry *registry_catalog(const Schema *const *schemas,uint32_t n,size_t max_bytes){
    if(!schemas)return nullptr;
    auto *r=allocate(nullptr,n);if(!r)return nullptr;
    for(uint32_t i=0;i<n;++i)r->entries[i].binding={schemas[i],unbound};
    if(!prepare(r,max_bytes,false)){registry_destroy(r);return nullptr;}
    return r;
}
Registry *registry_bind(ecs::EcsWorld *w,const ComponentBinding *bindings,uint32_t n,size_t max_bytes){
    if(!w||!bindings)return nullptr;
    auto *r=allocate(w,n);if(!r)return nullptr;
    for(uint32_t i=0;i<n;++i)r->entries[i].binding=bindings[i];
    if(!prepare(r,max_bytes,true)||!index_bindings(r)){registry_destroy(r);return nullptr;}
    return r;
}
Registry *registry_register(ecs::EcsWorld *w,const ComponentSpec *specs,uint32_t n,size_t max_bytes){
    if(!w||!specs||size_t(n)>SIZE_MAX/sizeof(ecs::EcsComponentDesc)||size_t(n)>SIZE_MAX/sizeof(ecs::EcsComponent))return nullptr;
    auto *r=allocate(w,n);if(!r)return nullptr;
    uint32_t edges=0;
    for(uint32_t i=0;i<n;++i){const auto &s=specs[i];r->entries[i].binding={s.schema,unbound};
        if((s.required_count&&!s.required)||s.required_count>UINT32_MAX-edges){registry_destroy(r);return nullptr;}edges+=s.required_count;}
    if(size_t(edges)>SIZE_MAX/sizeof(ecs::EcsBundleRequirement)||!prepare(r,max_bytes,false)){registry_destroy(r);return nullptr;}
    auto *descs=static_cast<ecs::EcsComponentDesc *>(malloc(size_t(n)*sizeof(ecs::EcsComponentDesc)));
    auto *ids=static_cast<ecs::EcsComponent *>(malloc(size_t(n)*sizeof(ecs::EcsComponent)));
    auto *req=edges?static_cast<ecs::EcsBundleRequirement *>(malloc(size_t(edges)*sizeof(ecs::EcsBundleRequirement))):nullptr;
    bool ok=descs&&ids&&(!edges||req);uint32_t at=0;
    for(uint32_t i=0;ok&&i<n;++i){
        descs[i]=r->entries[i].binding.schema->storage;const auto &s=specs[i];const auto *source=registry_find(r,s.schema->key);
        if(!source){ok=false;break;}
        for(uint32_t j=0;j<s.required_count;++j){const auto *required=registry_find(r,s.required[j]);
            if(!required||!schema_default_valid(*required->binding.schema)){ok=false;break;}
            req[at++]={uint32_t(source-r->entries),uint32_t(required-r->entries),true,required->binding.schema->initial};}
    }
    if(ok)ok=at==edges&&ecs::ecs_register_bundle(w,descs,n,req,edges,ids)==ecs::ECS_OK;
    if(ok){for(uint32_t i=0;i<n;++i){r->entries[i].binding.component=ids[i];r->by_id[i]={ids[i],i};}qsort(r->by_id,n,sizeof(IdEntry),id_compare);}
    free(descs);free(ids);free(req);if(!ok){registry_destroy(r);return nullptr;}return r;
}
void registry_destroy(Registry *r){if(r){free(r->entries);free(r->by_id);free(r);}}
uint32_t registry_count(const Registry *r){return r?r->count:0;}
const RegistryEntry *registry_entry(const Registry *r,uint32_t i){return r&&i<r->count?r->entries+i:nullptr;}
const RegistryEntry *registry_find(const Registry *r,const char *key){
    if(!r||!key)return nullptr;
    uint32_t lo=0,hi=r->count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(r->entries[mid].binding.schema->key,key)<0)lo=mid+1;else hi=mid;}
    return lo<r->count&&!strcmp(r->entries[lo].binding.schema->key,key)?r->entries+lo:nullptr;
}
const RegistryEntry *registry_find_component(const Registry *r,ecs::EcsComponent id){
    if(!r||!r->by_id)return nullptr;
    uint32_t lo=0,hi=r->count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(r->by_id[mid].id<id)lo=mid+1;else hi=mid;}
    return lo<r->count&&r->by_id[lo].id==id?r->entries+r->by_id[lo].index:nullptr;
}
uint32_t registry_index(const Registry *r,const RegistryEntry *e){
    if(!r||!e)return UINT32_MAX;
    const uintptr_t base=uintptr_t(r->entries),ptr=uintptr_t(e);
    if(ptr<base||(ptr-base)%sizeof(RegistryEntry)||(ptr-base)/sizeof(RegistryEntry)>=r->count)return UINT32_MAX;
    return uint32_t((ptr-base)/sizeof(RegistryEntry));
}
ecs::EcsWorld *registry_world(const Registry *r){return r?r->world:nullptr;}
size_t registry_native_bytes(const Registry *r){return r?r->storage:0;}
size_t registry_native_alignment(const Registry *r){return r?r->alignment:0;}
size_t registry_allocated_bytes(const Registry *r){return r?r->bytes:0;}
uint64_t registry_signature(const Registry *r){return r?r->signature:0;}
} // namespace veingine::schema
