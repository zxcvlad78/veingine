#include "native_internal.hpp"
#include "detail.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <string.h>

namespace veingine::ecsdb::detail {
NativeSession *active(void *opaque){
    auto *s=static_cast<NativeSession *>(opaque);
    return owner(s)&&(s->phase==Phase::attach||s->phase==Phase::tick||s->phase==Phase::detach)?s:nullptr;
}
vng_status error(NativeSession &s,vng_status status,const char *message){
    snprintf(s.error,sizeof(s.error),"%s",message);return status;
}
vng_status success(NativeSession &s){s.error[0]=0;return VNG_OK;}
vng_status permit(NativeSession &s,uint32_t capability,bool mutation){
    if((s.api.base.base.capabilities&capability)!=capability)return error(s,VNG_DENIED,"native capability denied");
    if(query_scope_active&&capability!=VNG_ECSDB_READ)return error(s,VNG_BAD_STATE,"native query is read-only");
    if(mutation&&s.phase!=Phase::tick)return error(s,VNG_BAD_STATE,"world mutation requires native tick");
    return VNG_OK;
}
namespace {
vng_status diagnostic(NativeSession &s,const DraftDiagnostic &d,vng_status status){
    draft_diagnostic_format(d,s.error,sizeof(s.error));return status;
}
bool entity(NativeSession &s,vng_entity handle,ecs::EcsEntity *out){
    const ecs::EcsEntity e{handle.index,handle.generation};
    if(handle.session!=s.id||!ecs::ecs_alive(schema::registry_world(s.db),e))return false;
    *out=e;return true;
}
extern "C" {
static vng_status component_find(void *ctx,const char *key,uint32_t *index,uint64_t *wire_bytes){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    if(!key||!index||!wire_bytes)return error(*s,VNG_INVALID,"invalid component lookup");
    const auto *e=schema::registry_find(s->db,key);
    if(!e)return error(*s,VNG_NOT_FOUND,"unknown component");
    *index=schema::registry_index(s->db,e);*wire_bytes=e->wire_size;return success(*s);
}
static vng_status reset(void *ctx){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_COMPOSE);if(status!=VNG_OK)return status;
    draft_reset(s->draft);return success(*s);
}
static vng_status add(void *ctx,const char *key){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_COMPOSE);if(status!=VNG_OK)return status;
    DraftDiagnostic d{};
    if(!draft_add(s->draft,key,&d))return diagnostic(*s,d,d.code==DraftError::unknown_component?VNG_NOT_FOUND:VNG_INVALID);
    return success(*s);
}
static vng_status property(void *ctx,const char *key,const char *field,const char *value){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_COMPOSE);if(status!=VNG_OK)return status;
    DraftDiagnostic d{};
    if(!draft_property(s->draft,key,field,value,&d))return diagnostic(*s,d,VNG_INVALID);
    return success(*s);
}
static vng_status spawn(void *ctx,vng_entity *out){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_COMPOSE,true);if(status!=VNG_OK)return status;
    if(!out)return error(*s,VNG_INVALID,"invalid spawn output");
    DraftDiagnostic d{};ecs::EcsEntity e{};
    const auto r=draft_spawn(s->draft,&e,&d);
    if(r!=ecs::ECS_OK)return diagnostic(*s,d,status_from_ecs(r));
    *out={s->id,e.index,e.generation};return success(*s);
}
static vng_status read(void *ctx,vng_entity handle,uint32_t index,void *wire,uint64_t size){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_READ);if(status!=VNG_OK)return status;
    ecs::EcsEntity e{};if(!entity(*s,handle,&e))return error(*s,VNG_STALE,"stale or foreign entity");
    const auto *entry=schema::registry_entry(s->db,index);
    if(!entry||size!=entry->wire_size||(size&&!wire))return error(*s,VNG_INVALID,"invalid component index or wire length");
    auto *world=schema::registry_world(s->db);
    const void *value=nullptr;
    if(entry->binding.schema->storage.size){
        value=ecs::ecs_get_const(world,e,entry->binding.component);
        if(!value)return error(*s,VNG_NOT_FOUND,"component not present or unreadable");
    }else if(!ecs::ecs_has(world,e,entry->binding.component)){
        return error(*s,VNG_NOT_FOUND,"tag not present");
    }
    if(!schema::registry_wire_encode(*entry,value,wire,size_t(size)))return error(*s,VNG_INVALID,"component encode failed");
    return success(*s);
}
static vng_status write_property(void *ctx,vng_entity handle,uint32_t index,const char *field,const char *value){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_WRITE,true);if(status!=VNG_OK)return status;
    ecs::EcsEntity e{};if(!entity(*s,handle,&e))return error(*s,VNG_STALE,"stale or foreign entity");
    const auto *entry=schema::registry_entry(s->db,index);
    if(!entry||!field||!value)return error(*s,VNG_INVALID,"invalid component property");
    const auto &schema=*entry->binding.schema;
    const auto *p=find_property(schema,field);
    if(!p){DraftDiagnostic d{};diagnose(&d,DraftError::unknown_field,schema.key,field);return diagnostic(*s,d,VNG_INVALID);}
    auto *world=veingine::schema::registry_world(s->db);
    const auto *current=ecs::ecs_get_const(world,e,entry->binding.component);
    if(!current)return error(*s,VNG_NOT_FOUND,"component not present or unreadable");
    // Aligned session-owned largest-component scratch, not a second live state.
    // Preserve unreflected native fields; validate whole value before ECS set.
    memcpy(s->scratch,current,schema.storage.size);
    DraftDiagnostic d{};
    if(!veingine::schema::property_parse(*p,s->scratch,value)){
        diagnose(&d,DraftError::invalid_value,schema.key,field);return diagnostic(*s,d,VNG_INVALID);
    }
    if(!veingine::schema::schema_value_valid(schema,s->scratch)){
        diagnose(&d,DraftError::invalid_component_value,schema.key);return diagnostic(*s,d,VNG_INVALID);
    }
    const auto r=ecs::ecs_set(world,e,entry->binding.component,s->scratch);
    if(r!=ecs::ECS_OK)return error(*s,status_from_ecs(r),"ECS property update failed");
    return success(*s);
}
static vng_status despawn(void *ctx,vng_entity handle){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_DESPAWN,true);if(status!=VNG_OK)return status;
    ecs::EcsEntity e{};if(!entity(*s,handle,&e))return error(*s,VNG_STALE,"stale or foreign entity");
    const auto r=ecs::ecs_despawn(schema::registry_world(s->db),e);
    if(r!=ecs::ECS_OK)return error(*s,status_from_ecs(r),"ECS despawn failed");
    return success(*s);
}
static vng_status field_find(void *ctx,uint32_t index,const char *key,uint32_t *field,uint64_t *wire_bytes){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    const auto status=permit(*s,VNG_ECSDB_READ);if(status!=VNG_OK)return status;
    const auto *entry=schema::registry_entry(s->db,index);
    if(!entry||!key||!field||!wire_bytes)return error(*s,VNG_INVALID,"invalid field lookup");
    const auto &schema=*entry->binding.schema;
    const auto *p=find_property(schema,key);
    if(!p)return error(*s,VNG_NOT_FOUND,"unknown reflected field");
    const auto ordinal=uint32_t(p-schema.properties);
    size_t bytes{};
    if(!veingine::schema::registry_wire_selected_size(*entry,&ordinal,1,&bytes))
        return error(*s,VNG_INVALID,"invalid reflected field");
    *field=ordinal;*wire_bytes=bytes;return success(*s);
}
static vng_status last_error(void *ctx,char *out,uint64_t capacity){
    auto *s=active(ctx);if(!s)return VNG_BAD_STATE;
    if(!out||!capacity||capacity>SIZE_MAX)return VNG_INVALID;
    const int written=snprintf(out,size_t(capacity),"%s",s->error);
    return written>=0&&uint64_t(written)<capacity?VNG_OK:VNG_LIMIT;
}
} // extern "C"
}
vng_ecsdb_api_v3 native_api(NativeSession *s,uint32_t capabilities){
    const bool v3=s->module.version==VNG_ECSDB_ABI_V3;
    const bool v2=v3||s->module.version==VNG_ECSDB_ABI_V2;
    const auto size=v3?sizeof(vng_ecsdb_api_v3):v2?sizeof(vng_ecsdb_api_v2):sizeof(vng_ecsdb_api_v1);
    return {{{s->module.version,uint32_t(size),capabilities,s,
        component_find,reset,add,property,spawn,read,write_property,despawn,last_error},v2?native_query:nullptr},
        v3?field_find:nullptr,v3?native_query_projected:nullptr};
}
} // namespace veingine::ecsdb::detail
