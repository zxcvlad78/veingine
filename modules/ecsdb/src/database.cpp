#include "detail.hpp"
#include "veingine/memory/aligned.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::ecsdb {
namespace {
int id_compare(const void *a,const void *b){const auto x=*static_cast<const ecs::EcsComponent *>(a),y=*static_cast<const ecs::EcsComponent *>(b);return x<y?-1:x>y;}
}
Database *database_create(ecs::EcsWorld *w,const Binding *b,uint32_t n,size_t max_bytes){return schema::registry_bind(w,b,n,max_bytes);}
Database *database_register(ecs::EcsWorld *w,const ComponentSpec *s,uint32_t n,size_t bytes){return schema::registry_register(w,s,n,bytes);}
Database *database_catalog(const schema::Schema *const *s,uint32_t n,size_t bytes){return schema::registry_catalog(s,n,bytes);}
void database_destroy(Database *d){schema::registry_destroy(d);}
uint32_t database_count(const Database *d){return schema::registry_count(d);}
const Binding *database_binding(const Database *d,uint32_t i){const auto *e=schema::registry_entry(d,i);return e?&e->binding:nullptr;}
const Entry *find_entry(const Database *d,const char *key){return schema::registry_find(d,key);}
const Binding *database_find(const Database *d,const char *key){const auto *e=find_entry(d,key);return e?&e->binding:nullptr;}
uint64_t database_signature(const Database *d){return schema::registry_signature(d);}
Draft *draft_create(const Database *d){
    if(!d)return nullptr;
    auto *world=schema::registry_world(d);
    const auto count=database_count(d);
    const auto capacity=world?ecs::ecs_stats(world).components:count;
    if(capacity<count||size_t(capacity)>SIZE_MAX/sizeof(ecs::EcsComponent)||size_t(capacity)>SIZE_MAX/sizeof(void *))return nullptr;
    auto *a=static_cast<Draft *>(calloc(1,sizeof(Draft)));if(!a)return nullptr;
    a->db=d;const size_t bytes=schema::registry_native_bytes(d);
    a->bytes=static_cast<uint8_t *>(memory::allocate_aligned(bytes?bytes:1,schema::registry_native_alignment(d)));
    if(!a->bytes){draft_destroy(a);return nullptr;}
    a->presence_words=presence_word_count(count);
    a->present=static_cast<uint64_t *>(calloc(a->presence_words,sizeof(*a->present)));
    a->component_capacity=world?capacity:0;
    if(world){a->components=static_cast<ecs::EcsComponent *>(malloc(size_t(capacity)*sizeof(ecs::EcsComponent)));
        a->initials=static_cast<const void **>(malloc(size_t(capacity)*sizeof(void *)));}
    if(!a->bytes||!a->present||(world&&(!a->components||!a->initials))){draft_destroy(a);return nullptr;}
    return a;
}
void draft_destroy(Draft *a){if(a){memory::free_aligned(a->bytes);free(a->present);free(a->components);free(a->initials);free(a);}}
void draft_reset(Draft *a){if(a)memset(a->present,0,size_t(a->presence_words)*sizeof(*a->present));}
bool draft_add_entry(Draft *a,const Entry *e){
    if(!a||!e)return false;
    const uint32_t i=schema::registry_index(a->db,e);if(i>=database_count(a->db)||draft_present(a,i))return false;
    const auto &s=*e->binding.schema;
    if(s.storage.size){if(s.initial)memcpy(a->bytes+e->native_offset,s.initial,s.storage.size);else memset(a->bytes+e->native_offset,0,s.storage.size);}
    draft_mark_present(a,i);return true;
}
bool draft_add(Draft *a,const char *key,DraftDiagnostic *diagnostic){
    if(diagnostic)*diagnostic={};
    if(!a||!key||!*key){diagnose(diagnostic,DraftError::invalid_argument);return false;}
    const auto *e=find_entry(a->db,key);
    if(!e){diagnose(diagnostic,DraftError::unknown_component,key);return false;}
    if(!draft_add_entry(a,e)){diagnose(diagnostic,DraftError::duplicate_component,key);return false;}
    return true;
}
bool draft_property(Draft *a,const char *key,const char *field,const char *value,DraftDiagnostic *diagnostic){
    if(diagnostic)*diagnostic={};
    if(!a||!key||!*key||!field||!*field||!value){diagnose(diagnostic,DraftError::invalid_argument,key,field);return false;}
    const auto *e=find_entry(a->db,key);
    if(!e){diagnose(diagnostic,DraftError::unknown_component,key);return false;}
    if(!draft_present(a,schema::registry_index(a->db,e))){diagnose(diagnostic,DraftError::component_not_present,key);return false;}
    const auto *property=find_property(*e->binding.schema,field);
    if(!property){diagnose(diagnostic,DraftError::unknown_field,key,field);return false;}
    if(!schema::property_parse(*property,a->bytes+e->native_offset,value)){
        diagnose(diagnostic,DraftError::invalid_value,key,field);return false;
    }
    return true;
}
bool draft_set_native(Draft *a,uint32_t i,const void *value){
    if(!a||i>=database_count(a->db))return false;
    const auto &e=*schema::registry_entry(a->db,i);const auto &s=*e.binding.schema;
    if((s.storage.size&&(!value||(uintptr_t(value)&(s.storage.alignment-1))))||!schema::schema_value_valid(s,value))return false;
    if(s.storage.size)memmove(a->bytes+e.native_offset,value,s.storage.size);
    draft_mark_present(a,i);return true;
}
const void *draft_value(const Draft *a,uint32_t i){
    if(!a||i>=database_count(a->db)||!draft_present(a,i))return nullptr;
    const auto &e=*schema::registry_entry(a->db,i);const auto *value=a->bytes+e.native_offset;
    return schema::schema_value_valid(*e.binding.schema,e.binding.schema->storage.size?value:nullptr)?value:nullptr;
}
const void *draft_value(const Draft *a,const char *key){
    if(!a)return nullptr;
    const auto *e=find_entry(a->db,key);return e?draft_value(a,uint32_t(schema::registry_index(a->db,e))):nullptr;
}
namespace {
// Actual ECS closure validation: explicit values and implicit requirement
// defaults go through the same schema; a zero default is not silently treated
// as the schema's (possibly different) authored initial value.
struct InitialValidation {Draft *draft;DraftDiagnostic *diagnostic;};
bool check_initial(ecs::EcsComponent id,const void *value,void *context){
    const auto &validation=*static_cast<const InitialValidation *>(context);
    auto &a=*validation.draft;const auto *e=schema::registry_find_component(a.db,id);
    if(!e)return true;
    const auto &s=*e->binding.schema;
    if(!value&&s.storage.size){memset(a.bytes+e->native_offset,0,s.storage.size);value=a.bytes+e->native_offset;}
    if(!schema::schema_value_valid(s,value)){
        diagnose(validation.diagnostic,DraftError::invalid_required_default,s.key);
        return false;
    }
    return true;
}
}
namespace {
ecs::EcsStatus draft_composition(Draft *a,ecs::EcsTypes extra,ecs::EcsTypes *composition,DraftDiagnostic *diagnostic){
    if(!a||(extra.count&&!extra.ids))return ecs::ECS_INVALID;
    if(extra.count>a->component_capacity)return ecs::ECS_LIMIT;
    for(uint32_t i=1;i<extra.count;++i)if(extra.ids[i]<=extra.ids[i-1])return ecs::ECS_INVALID;
    auto *world=schema::registry_world(a->db);if(!world)return ecs::ECS_INVALID;
    uint32_t n=0;PresenceCursor cursor{a,0,0};
    for(uint32_t i=next_present(cursor);i!=UINT32_MAX;i=next_present(cursor)){
        const auto &e=*schema::registry_entry(a->db,i);
        if(!schema::schema_value_valid(*e.binding.schema,e.binding.schema->storage.size?a->bytes+e.native_offset:nullptr)){
            diagnose(diagnostic,DraftError::invalid_component_value,e.binding.schema->key);return ecs::ECS_INVALID;
        }
        a->components[n++]=e.binding.component;
    }
    if(extra.count>a->component_capacity-n)return ecs::ECS_LIMIT;
    for(uint32_t i=0;i<extra.count;++i){
        if(const auto *e=schema::registry_find_component(a->db,extra.ids[i])){
            diagnose(diagnostic,DraftError::invalid_composition,e->binding.schema->key);return ecs::ECS_INVALID;
        }
        a->components[n++]=extra.ids[i];
    }
    qsort(a->components,n,sizeof(*a->components),id_compare);
    for(uint32_t i=1;i<n;++i)if(a->components[i]==a->components[i-1])return ecs::ECS_INVALID;
    memset(a->initials,0,size_t(n)*sizeof(*a->initials));
    cursor={a,0,0};
    for(uint32_t i=next_present(cursor);i!=UINT32_MAX;i=next_present(cursor)){
        const auto &e=*schema::registry_entry(a->db,i);
        uint32_t lo=0,hi=n;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a->components[mid]<e.binding.component)lo=mid+1;else hi=mid;}
        if(lo>=n||a->components[lo]!=e.binding.component)return ecs::ECS_INVALID;
        if(e.binding.schema->storage.size)a->initials[lo]=a->bytes+e.native_offset;
    }
    *composition={a->components,n};return ecs::ECS_OK;
}
}
namespace {
ecs::EcsStatus report_status(ecs::EcsStatus status,DraftDiagnostic *diagnostic,DraftError code){
    if(status!=ecs::ECS_OK&&diagnostic&&diagnostic->code==DraftError::none)
        diagnose(diagnostic,code,nullptr,nullptr,status);
    return status;
}
}
ecs::EcsStatus draft_reserve_with(Draft *a,ecs::EcsTypes extra,uint32_t capacity,DraftDiagnostic *diagnostic){
    if(diagnostic)*diagnostic={};
    ecs::EcsTypes composition{};const auto rc=draft_composition(a,extra,&composition,diagnostic);
    if(rc!=ecs::ECS_OK)return report_status(rc,diagnostic,DraftError::invalid_composition);
    InitialValidation validation{a,diagnostic};
    return report_status(ecs::ecs_reserve_values(schema::registry_world(a->db),composition,a->initials,capacity,check_initial,&validation),
                         diagnostic,DraftError::ecs_failure);
}
ecs::EcsStatus draft_spawn_many_with(Draft *a,ecs::EcsTypes extra,uint32_t count,ecs::EcsEntity *out,DraftDiagnostic *diagnostic){
    if(diagnostic)*diagnostic={};
    if(!out||!count||size_t(count)>SIZE_MAX/sizeof(*out)){
        diagnose(diagnostic,DraftError::invalid_argument);return ecs::ECS_INVALID;
    }
    ecs::EcsTypes composition{};const auto rc=draft_composition(a,extra,&composition,diagnostic);
    if(rc!=ecs::ECS_OK)return report_status(rc,diagnostic,DraftError::invalid_composition);
    InitialValidation validation{a,diagnostic};
    return report_status(ecs::ecs_spawn_many_values(schema::registry_world(a->db),composition,a->initials,count,out,check_initial,&validation),
                         diagnostic,DraftError::ecs_failure);
}
ecs::EcsStatus draft_spawn_many(Draft *a,uint32_t count,ecs::EcsEntity *out,DraftDiagnostic *diagnostic){return draft_spawn_many_with(a,{},count,out,diagnostic);}
ecs::EcsStatus draft_spawn(Draft *a,ecs::EcsEntity *out,DraftDiagnostic *diagnostic){
    if(!out){diagnose(diagnostic,DraftError::invalid_argument);return ecs::ECS_INVALID;}
    ecs::EcsEntity entity{};const auto status=draft_spawn_many(a,1,&entity,diagnostic);
    if(status==ecs::ECS_OK)*out=entity;
    return status;
}
} // namespace veingine::ecsdb
