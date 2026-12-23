#include "detail.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::ecsdb {
namespace {
int entry_compare(const void *a,const void *b){return strcmp(static_cast<const Entry *>(a)->binding.schema->key,static_cast<const Entry *>(b)->binding.schema->key);}
int id_compare(const void *a,const void *b){const auto x=*static_cast<const ecs::EcsComponent *>(a),y=*static_cast<const ecs::EcsComponent *>(b);return x<y?-1:x>y;}
}
namespace {
Database *allocate_database(ecs::EcsWorld *w,uint32_t n){
    if(!w||!n||size_t(n)>SIZE_MAX/sizeof(Entry))return nullptr;
    auto *d=static_cast<Database *>(calloc(1,sizeof(Database)));if(!d)return nullptr;
    d->entries=static_cast<Entry *>(calloc(n,sizeof(Entry)));d->world=w;d->count=n;d->alignment=sizeof(void *);
    if(!d->entries){database_destroy(d);return nullptr;}
    return d;
}
bool prepare_database(Database *d,size_t max_bytes,bool bound){
    for(uint32_t i=0;i<d->count;++i){
        auto &e=d->entries[i];const auto *s=e.binding.schema;
        if(!s||!schema::schema_valid(*s)||(s->storage.size&&!s->property_count)||
           (bound&&!ecs::ecs_component_matches(d->world,e.binding.component,s->storage))||
           !schema::schema_wire_size(*s,&e.wire_size))return false;
    }
    qsort(d->entries,d->count,sizeof(Entry),entry_compare);
    uint64_t h=schema::schema_set_signature_begin(d->count);
    for(uint32_t i=0;i<d->count;++i){
        auto &e=d->entries[i];const auto &s=*e.binding.schema;
        if(i&&!strcmp(s.key,d->entries[i-1].binding.schema->key))return false;
        if(bound)for(uint32_t j=0;j<i;++j)if(d->entries[j].binding.component==e.binding.component)return false;
        const size_t mask=s.storage.alignment-1;
        if(d->storage>SIZE_MAX-mask)return false;
        const size_t aligned=(d->storage+mask)&~mask;
        if(aligned>max_bytes||s.storage.size>max_bytes-aligned)return false;
        e.offset=aligned;d->storage=aligned+s.storage.size;
        if(s.storage.alignment>d->alignment)d->alignment=s.storage.alignment;
        h=schema::schema_set_signature_add(h,s);
    }
    d->signature=h;return true;
}
}
Database *database_create(ecs::EcsWorld *w,const Binding *b,uint32_t n,size_t max_bytes){
    if(!b)return nullptr;
    auto *d=allocate_database(w,n);if(!d)return nullptr;
    for(uint32_t i=0;i<n;++i)d->entries[i].binding=b[i];
    if(!prepare_database(d,max_bytes,true)){database_destroy(d);return nullptr;}
    return d;
}
Database *database_register(ecs::EcsWorld *w,const ComponentSpec *specs,uint32_t n,size_t max_bytes){
    if(!specs||size_t(n)>SIZE_MAX/sizeof(ecs::EcsComponentDesc)||size_t(n)>SIZE_MAX/sizeof(ecs::EcsComponent))return nullptr;
    auto *d=allocate_database(w,n);if(!d)return nullptr;
    uint32_t edges=0;
    for(uint32_t i=0;i<n;++i){
        const auto &s=specs[i];d->entries[i].binding.schema=s.schema;
        if((s.required_count&&!s.required)||s.required_count>UINT32_MAX-edges){database_destroy(d);return nullptr;}
        edges+=s.required_count;
    }
    if(size_t(edges)>SIZE_MAX/sizeof(ecs::EcsBundleRequirement)||!prepare_database(d,max_bytes,false)){database_destroy(d);return nullptr;}
    auto *descs=static_cast<ecs::EcsComponentDesc *>(malloc(size_t(n)*sizeof(ecs::EcsComponentDesc)));
    auto *ids=static_cast<ecs::EcsComponent *>(malloc(size_t(n)*sizeof(ecs::EcsComponent)));
    auto *req=edges?static_cast<ecs::EcsBundleRequirement *>(malloc(size_t(edges)*sizeof(ecs::EcsBundleRequirement))):nullptr;
    bool ok=descs&&ids&&(!edges||req);uint32_t at=0;
    for(uint32_t i=0;ok&&i<n;++i){
        descs[i]=d->entries[i].binding.schema->storage;
        const auto &s=specs[i];
        const auto *source=find_entry(d,s.schema->key);
        if(!source){ok=false;break;}
        for(uint32_t j=0;j<s.required_count;++j){
            const auto *required=find_entry(d,s.required[j]);
            if(!required||!schema::schema_default_valid(*required->binding.schema)){ok=false;break;}
            req[at++]={uint32_t(source-d->entries),uint32_t(required-d->entries),true,required->binding.schema->initial};
        }
    }
    if(ok)ok=at==edges&&ecs::ecs_register_bundle(w,descs,n,req,edges,ids)==ecs::ECS_OK;
    if(ok)for(uint32_t i=0;i<n;++i)d->entries[i].binding.component=ids[i];
    free(descs);free(ids);free(req);
    if(!ok){database_destroy(d);return nullptr;}
    return d;
}
void database_destroy(Database *d){if(d){free(d->entries);free(d);}}
uint32_t database_count(const Database *d){return d?d->count:0;}
const Binding *database_binding(const Database *d,uint32_t i){return d&&i<d->count?&d->entries[i].binding:nullptr;}
const Entry *find_entry(const Database *d,const char *key){
    if(!d||!key)return nullptr;
    uint32_t l=0,r=d->count;
    while(l<r){const auto m=l+(r-l)/2;if(strcmp(d->entries[m].binding.schema->key,key)<0)l=m+1;else r=m;}
    return l<d->count&&!strcmp(d->entries[l].binding.schema->key,key)?d->entries+l:nullptr;
}
const Binding *database_find(const Database *d,const char *key){const auto *e=find_entry(d,key);return e?&e->binding:nullptr;}
uint64_t database_signature(const Database *d){return d?d->signature:0;}
Draft *draft_create(const Database *d){
    if(!d)return nullptr;
    const auto capacity=ecs::ecs_stats(d->world).components;
    if(capacity<d->count||size_t(capacity)>SIZE_MAX/sizeof(ecs::EcsComponent)||size_t(capacity)>SIZE_MAX/sizeof(void *))return nullptr;
    auto *a=static_cast<Draft *>(calloc(1,sizeof(Draft)));if(!a)return nullptr;
    a->db=d;void *bytes{};
    if(posix_memalign(&bytes,d->alignment,d->storage?d->storage:1)!=0){draft_destroy(a);return nullptr;}
    a->bytes=static_cast<uint8_t *>(bytes);
    a->present=static_cast<uint8_t *>(calloc(d->count,1));
    a->component_capacity=capacity;
    a->components=static_cast<ecs::EcsComponent *>(malloc(size_t(capacity)*sizeof(ecs::EcsComponent)));
    a->initials=static_cast<const void **>(malloc(size_t(capacity)*sizeof(void *)));
    if(!a->bytes||!a->present||!a->components||!a->initials){draft_destroy(a);return nullptr;}
    return a;
}
void draft_destroy(Draft *a){if(a){free(a->bytes);free(a->present);free(a->components);free(a->initials);free(a);}}
void draft_reset(Draft *a){if(a)memset(a->present,0,a->db->count);}
bool draft_add_entry(Draft *a,const Entry *e){
    if(!a||!e)return false;
    const size_t i=size_t(e-a->db->entries);if(i>=a->db->count||a->present[i])return false;
    const auto &s=*e->binding.schema;
    if(s.storage.size){if(s.initial)memcpy(a->bytes+e->offset,s.initial,s.storage.size);else memset(a->bytes+e->offset,0,s.storage.size);}
    a->present[i]=1;return true;
}
bool draft_add(Draft *a,const char *key){return a&&draft_add_entry(a,find_entry(a->db,key));}
bool draft_property(Draft *a,const char *key,const char *field,const char *value){
    if(!a||!field||!value)return false;
    const auto *e=find_entry(a->db,key);if(!e||!a->present[e-a->db->entries])return false;
    const auto &s=*e->binding.schema;
    for(uint32_t i=0;i<s.property_count;++i)if(!strcmp(field,s.properties[i].key))return schema::property_parse(s.properties[i],a->bytes+e->offset,value);
    return false;
}
bool draft_set_native(Draft *a,uint32_t i,const void *value){
    if(!a||i>=a->db->count)return false;
    const auto &e=a->db->entries[i];const auto &s=*e.binding.schema;
    if((s.storage.size&&(!value||(uintptr_t(value)&(s.storage.alignment-1))))||!schema::schema_value_valid(s,value))return false;
    if(s.storage.size)memmove(a->bytes+e.offset,value,s.storage.size);
    a->present[i]=1;return true;
}
const void *draft_value(const Draft *a,uint32_t i){
    if(!a||i>=a->db->count||!a->present[i])return nullptr;
    const auto &e=a->db->entries[i];const auto *value=a->bytes+e.offset;
    return schema::schema_value_valid(*e.binding.schema,e.binding.schema->storage.size?value:nullptr)?value:nullptr;
}
const void *draft_value(const Draft *a,const char *key){
    if(!a)return nullptr;
    const auto *e=find_entry(a->db,key);return e?draft_value(a,uint32_t(e-a->db->entries)):nullptr;
}
ecs::EcsStatus draft_spawn_many_with(Draft *a,ecs::EcsTypes extra,uint32_t count,ecs::EcsEntity *out){
    if(!a||!out||!count||size_t(count)>SIZE_MAX/sizeof(*out)||(extra.count&&!extra.ids))return ecs::ECS_INVALID;
    if(extra.count>a->component_capacity)return ecs::ECS_LIMIT;
    for(uint32_t i=1;i<extra.count;++i)if(extra.ids[i]<=extra.ids[i-1])return ecs::ECS_INVALID;
    const auto &d=*a->db;uint32_t n=0;
    for(uint32_t i=0;i<d.count;++i)if(a->present[i]){
        const auto &e=d.entries[i];
        if(!schema::schema_value_valid(*e.binding.schema,e.binding.schema->storage.size?a->bytes+e.offset:nullptr))return ecs::ECS_INVALID;
        a->components[n++]=e.binding.component;
    }
    if(extra.count>a->component_capacity-n)return ecs::ECS_LIMIT;
    for(uint32_t i=0;i<extra.count;++i)a->components[n++]=extra.ids[i];
    qsort(a->components,n,sizeof(*a->components),id_compare);
    for(uint32_t i=1;i<n;++i)if(a->components[i]==a->components[i-1])return ecs::ECS_INVALID;
    memset(a->initials,0,size_t(n)*sizeof(*a->initials));
    for(uint32_t i=0;i<d.count;++i)if(a->present[i]){
        const auto &e=d.entries[i];
        uint32_t lo=0,hi=n;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a->components[mid]<e.binding.component)lo=mid+1;else hi=mid;}
        if(lo>=n||a->components[lo]!=e.binding.component)return ecs::ECS_INVALID;
        if(e.binding.schema->storage.size)a->initials[lo]=a->bytes+e.offset;
    }
    return ecs::ecs_spawn_many_values(d.world,{a->components,n},a->initials,count,out);
}
ecs::EcsStatus draft_spawn_many(Draft *a,uint32_t count,ecs::EcsEntity *out){return draft_spawn_many_with(a,{},count,out);}
ecs::EcsStatus draft_spawn(Draft *a,ecs::EcsEntity *out){
    if(!out)return ecs::ECS_INVALID;
    ecs::EcsEntity entity{};const auto status=draft_spawn_many(a,1,&entity);
    if(status==ecs::ECS_OK)*out=entity;
    return status;
}
} // namespace veingine::ecsdb
