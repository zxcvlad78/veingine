#include "detail.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::ecsdb {
namespace {
int entry_compare(const void *a,const void *b){return strcmp(static_cast<const Entry *>(a)->binding.schema->key,static_cast<const Entry *>(b)->binding.schema->key);}
int id_compare(const void *a,const void *b){const auto x=*static_cast<const ecs::EcsComponent *>(a),y=*static_cast<const ecs::EcsComponent *>(b);return x<y?-1:x>y;}
void hash_byte(uint64_t &h,uint8_t v){h=(h^v)*UINT64_C(1099511628211);}
void hash_num(uint64_t &h,uint64_t v){for(unsigned i=0;i<8;++i)hash_byte(h,uint8_t(v>>(i*8)));}
}
Database *database_create(ecs::EcsWorld *w,const Binding *b,uint32_t n,size_t max_bytes){
    if(!w||!b||!n||size_t(n)>SIZE_MAX/sizeof(Entry))return nullptr;
    auto *d=static_cast<Database *>(calloc(1,sizeof(Database)));
    if(!d)return nullptr;
    d->entries=static_cast<Entry *>(calloc(n,sizeof(Entry)));d->world=w;d->count=n;d->alignment=sizeof(void *);
    if(!d->entries){database_destroy(d);return nullptr;}
    for(uint32_t i=0;i<n;++i){
        if(!b[i].schema||!schema::schema_valid(*b[i].schema)||!ecs::ecs_component_matches(w,b[i].component,b[i].schema->storage)){
            database_destroy(d);return nullptr;
        }
        auto &e=d->entries[i];e.binding=b[i];
        if(!schema::schema_wire_size(*b[i].schema,&e.wire_size)) {database_destroy(d);return nullptr;}
    }
    qsort(d->entries,n,sizeof(Entry),entry_compare);
    uint64_t h=UINT64_C(14695981039346656037);hash_num(h,n);
    for(uint32_t i=0;i<n;++i){
        auto &e=d->entries[i];const auto &s=*e.binding.schema;
        if(i&&!strcmp(s.key,d->entries[i-1].binding.schema->key)){database_destroy(d);return nullptr;}
        for(uint32_t j=0;j<i;++j)if(d->entries[j].binding.component==e.binding.component){database_destroy(d);return nullptr;}
        const size_t mask=s.storage.alignment-1;
        if(d->storage>SIZE_MAX-mask){database_destroy(d);return nullptr;}
        const size_t aligned=(d->storage+mask)&~mask;
        if(aligned>max_bytes||s.storage.size>max_bytes-aligned){database_destroy(d);return nullptr;}
        e.offset=aligned;d->storage=aligned+s.storage.size;
        if(s.storage.alignment>d->alignment)d->alignment=s.storage.alignment;
        hash_num(h,schema::schema_wire_signature(s));
    }
    d->signature=h;return d;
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
    if(capacity<d->count||size_t(capacity)>SIZE_MAX/sizeof(ecs::EcsComponent))return nullptr;
    auto *a=static_cast<Draft *>(calloc(1,sizeof(Draft)));if(!a)return nullptr;
    a->db=d;void *bytes{};
    if(posix_memalign(&bytes,d->alignment,d->storage?d->storage:1)!=0){draft_destroy(a);return nullptr;}
    a->bytes=static_cast<uint8_t *>(bytes);
    a->present=static_cast<uint8_t *>(calloc(d->count,1));
    a->component_capacity=capacity;
    a->components=static_cast<ecs::EcsComponent *>(malloc(size_t(capacity)*sizeof(ecs::EcsComponent)));
    if(!a->bytes||!a->present||!a->components){draft_destroy(a);return nullptr;}
    return a;
}
void draft_destroy(Draft *a){if(a){free(a->bytes);free(a->present);free(a->components);free(a);}}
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
    auto status=ecs::ecs_spawn_many(d.world,{a->components,n},count,out);
    if(status!=ecs::ECS_OK)return status;
    for(uint32_t i=0;i<d.count;++i)if(a->present[i]){
        const auto &e=d.entries[i];if(!e.binding.schema->storage.size)continue;
        for(uint32_t j=0;j<count;++j){
            status=ecs::ecs_set(d.world,out[j],e.binding.component,a->bytes+e.offset);
            if(status!=ecs::ECS_OK){
                for(uint32_t k=0;k<count;++k){ecs::ecs_despawn(d.world,out[k]);out[k]={};}
                return status;
            }
        }
    }
    return ecs::ECS_OK;
}
ecs::EcsStatus draft_spawn_many(Draft *a,uint32_t count,ecs::EcsEntity *out){return draft_spawn_many_with(a,{},count,out);}
ecs::EcsStatus draft_spawn(Draft *a,ecs::EcsEntity *out){
    if(!out)return ecs::ECS_INVALID;
    ecs::EcsEntity entity{};const auto status=draft_spawn_many(a,1,&entity);
    if(status==ecs::ECS_OK)*out=entity;
    return status;
}
} // namespace veingine::ecsdb
