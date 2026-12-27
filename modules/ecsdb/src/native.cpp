#include "native_internal.hpp"
#include "veingine/memory/aligned.hpp"
#include "veingine/algorithm/identity.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

namespace veingine::ecsdb {
namespace {
uint64_t session_counter;
vng_status release(NativeSession *s){
    if(!s)return VNG_OK;
    // Reject reentry/API use during destroy and OS library finalization. Keep
    // the session memory alive until both have finished, even after a failed
    // attach. A borrowed static callback has no owned code to release.
    s->phase=detail::Phase::release;
    const auto status=detail::release_native_code(&s->owned,s->user);
    draft_destroy(s->draft);memory::free_aligned(s->scratch);free(s->query_types);free(s->query_columns);free(s->query_fields);free(s);return status;
}
void callback_failure(NativeSession *s,vng_status status){
    if(!s->error[0])snprintf(s->error,sizeof(s->error),"native callback failed (status %u)",status);
}
vng_status open_failure(NativeSession *s,vng_status status,char *error,size_t capacity,const char *message){
    detail::native_error_copy(error,capacity,message);
    if(release(s)!=VNG_OK){
        if(error&&capacity){const size_t n=strlen(error);if(n<capacity)snprintf(error+n,capacity-n,"; native cleanup failed");}
        return VNG_BACKEND_ERROR;
    }
    return status;
}
}
void detail::native_error_copy(char *out,size_t cap,const char *message){
    if(out&&cap)snprintf(out,cap,"%s",message);
}
bool detail::owner(const NativeSession *s){return s&&threading::same_thread(s->owner,threading::current_thread());}
namespace {
bool valid_query_grants(uint32_t caps){
    return (!(caps&VNG_ECSDB_QUERY)||(caps&VNG_ECSDB_READ))&&
        (!(caps&VNG_ECSDB_PROJECT)||((caps&(VNG_ECSDB_READ|VNG_ECSDB_QUERY))==(VNG_ECSDB_READ|VNG_ECSDB_QUERY)));
}
}
bool detail::native_request_valid(const Database *db,uint32_t granted,NativeSession **out){
    return !query_scope_active&&db&&schema::registry_world(db)&&out&&!(granted&~uint32_t(VNG_ECSDB_CAPS_V3))&&valid_query_grants(granted);
}
bool detail::native_module_valid(const vng_native_module_v1 &m,uint32_t granted){
    const uint32_t supported=m.version==VNG_ECSDB_ABI_V1?VNG_ECSDB_CAPS_V1:
        m.version==VNG_ECSDB_ABI_V2?VNG_ECSDB_CAPS_V2:
        m.version==VNG_ECSDB_ABI_V3?VNG_ECSDB_CAPS_V3:0;
    return supported&&m.size==sizeof(m)&&!(granted&~supported)&&
        !(m.required_capabilities&~granted)&&
        valid_query_grants(granted)&&valid_query_grants(m.required_capabilities)&&
        m.attach&&m.tick&&m.detach;
}
vng_status detail::native_session_open_owned(const Database *db,const vng_native_module_v1 &module,uint32_t granted,
    void *user,OwnedNativeCode owned,NativeSession **out,char *error,size_t capacity){
    native_error_copy(error,capacity,"");
    if(!native_request_valid(db,granted,out)||!native_module_valid(module,granted)){
        native_error_copy(error,capacity,"invalid native module version, size, capabilities or registry");
        return release_native_code(&owned,user)==VNG_OK?VNG_INVALID:VNG_BACKEND_ERROR;
    }
    auto *s=static_cast<NativeSession *>(calloc(1,sizeof(NativeSession)));
    if(!s){native_error_copy(error,capacity,"native session allocation failed");
        return release_native_code(&owned,user)==VNG_OK?VNG_MEMORY:VNG_BACKEND_ERROR;}
    *s={};s->db=db;s->owner=threading::current_thread();s->id=algorithm::next_identity(session_counter);
    s->module=module;s->user=user;s->owned=owned;
    if(!s->id)return open_failure(s,VNG_LIMIT,error,capacity,"native session identities exhausted");
    if(granted&VNG_ECSDB_COMPOSE){
        s->draft=draft_create(db);
        if(!s->draft)return open_failure(s,VNG_MEMORY,error,capacity,"native draft allocation failed");
    }
    if(granted&VNG_ECSDB_WRITE){
        size_t scratch_bytes=1;
        for(uint32_t i=0;i<schema::registry_count(db);++i){
            const auto n=schema::registry_entry(db,i)->binding.schema->storage.size;
            if(n>scratch_bytes)scratch_bytes=n;
        }
        s->scratch=memory::allocate_aligned(scratch_bytes,schema::registry_native_alignment(db));
        if(!s->scratch)
            return open_failure(s,VNG_MEMORY,error,capacity,"native property workspace allocation failed");
    }
    if(granted&VNG_ECSDB_QUERY){
        const auto count=schema::registry_count(db);
        if(size_t(count)>SIZE_MAX/sizeof(ecs::EcsComponent))
            return open_failure(s,VNG_LIMIT,error,capacity,"native query workspace size overflow");
        if(count){
            s->query_types=static_cast<ecs::EcsComponent *>(malloc(size_t(count)*sizeof(ecs::EcsComponent)));
            if(!s->query_types)return open_failure(s,VNG_MEMORY,error,capacity,"native query workspace allocation failed");
        }
    }
    s->api=detail::native_api(s,granted);s->phase=detail::Phase::attach;
    vng_status status=VNG_BACKEND_ERROR;
    try{status=s->module.attach(s->user,&s->api.base.base);}
    catch(...){native_error_copy(s->error,sizeof(s->error),"native attach threw an exception");}
    s->phase=detail::Phase::idle;
    if(status!=VNG_OK){callback_failure(s,status);return open_failure(s,VNG_BACKEND_ERROR,error,capacity,s->error);}
    s->error[0]=0;*out=s;return VNG_OK;
}
vng_status native_session_open(const Database *db,const vng_native_module_v1 &module,uint32_t granted,
                               void *user,NativeSession **out,char *error,size_t capacity){
    return detail::native_session_open_owned(db,module,granted,user,{},out,error,capacity);
}
vng_status native_session_tick(NativeSession *s,uint64_t delta_ns){
    if(!s||!delta_ns)return VNG_INVALID;
    if(detail::query_scope_active||!detail::owner(s)||s->phase!=detail::Phase::idle)return VNG_BAD_STATE;
    if(s->faulted)return VNG_FAULTED;
    s->error[0]=0;s->phase=detail::Phase::tick;
    vng_status result=VNG_BACKEND_ERROR;
    try{result=s->module.tick(s->user,&s->api.base.base,delta_ns);}
    catch(...){detail::native_error_copy(s->error,sizeof(s->error),"native tick threw an exception");}
    s->phase=detail::Phase::idle;
    if(result!=VNG_OK){
        s->faulted=true;callback_failure(s,result);return VNG_BACKEND_ERROR;
    }
    s->error[0]=0;return VNG_OK;
}
vng_status native_session_close(NativeSession *s){
    if(!s)return VNG_OK;
    if(detail::query_scope_active||!detail::owner(s)||s->phase!=detail::Phase::idle)return VNG_BAD_STATE;
    s->phase=detail::Phase::detach;
    vng_status result=VNG_OK;
    try{s->module.detach(s->user,&s->api.base.base);}catch(...){result=VNG_BACKEND_ERROR;}
    const auto cleanup=release(s);return result==VNG_OK?cleanup:result;
}
vng_status native_session_entity(NativeSession *s,ecs::EcsEntity e,vng_entity *out){
    if(!s||!out)return VNG_INVALID;
    if(detail::query_scope_active||!detail::owner(s)||s->phase!=detail::Phase::idle)return VNG_BAD_STATE;
    if(s->faulted)return VNG_FAULTED;
    if(!ecs::ecs_alive(schema::registry_world(s->db),e))return VNG_STALE;
    *out={s->id,e.index,e.generation};return VNG_OK;
}
const char *native_session_error(const NativeSession *s){return detail::owner(s)?s->error:"invalid native session or owner thread";}
} // namespace veingine::ecsdb
