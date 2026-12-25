#include "native_internal.hpp"
#include "veingine/algorithm/identity.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

namespace veingine::ecsdb {
namespace {
uint64_t session_counter;
void copy_error(char *out,size_t cap,const char *message){
    if(out&&cap)snprintf(out,cap,"%s",message);
}
void release(NativeSession *s){
    if(s){draft_destroy(s->draft);free(s->scratch);free(s);}
}
bool module_valid(const vng_native_module_v1 &m,uint32_t granted){
    return m.version==VNG_ECSDB_ABI_V1&&m.size==sizeof(m)&&
        !(granted&~uint32_t(VNG_ECSDB_CAPS_V1))&&!(m.required_capabilities&~granted)&&
        m.attach&&m.tick&&m.detach;
}
void callback_failure(NativeSession *s,vng_status status){
    if(!s->error[0])snprintf(s->error,sizeof(s->error),"native callback failed (status %u)",status);
}
}
bool detail::owner(const NativeSession *s){return s&&pthread_equal(s->owner,pthread_self());}
vng_status native_session_open(const Database *db,const vng_native_module_v1 &module,uint32_t granted,
                               void *user,NativeSession **out,char *error,size_t capacity){
    copy_error(error,capacity,"");
    if(!db||!schema::registry_world(db)||!out||!module_valid(module,granted)){
        copy_error(error,capacity,"invalid native module version, size, capabilities or registry");return VNG_INVALID;
    }
    auto *s=static_cast<NativeSession *>(calloc(1,sizeof(NativeSession)));
    if(!s){copy_error(error,capacity,"native session allocation failed");return VNG_MEMORY;}
    *s={};s->db=db;s->owner=pthread_self();s->id=algorithm::next_identity(session_counter);s->module=module;s->user=user;
    if(!s->id){release(s);copy_error(error,capacity,"native session identities exhausted");return VNG_LIMIT;}
    if(granted&VNG_ECSDB_COMPOSE){
        s->draft=draft_create(db);
        if(!s->draft){release(s);copy_error(error,capacity,"native draft allocation failed");return VNG_MEMORY;}
    }
    if(granted&VNG_ECSDB_WRITE){
        size_t scratch_bytes=1;
        for(uint32_t i=0;i<schema::registry_count(db);++i){
            const auto n=schema::registry_entry(db,i)->binding.schema->storage.size;
            if(n>scratch_bytes)scratch_bytes=n;
        }
        if(posix_memalign(&s->scratch,schema::registry_native_alignment(db),scratch_bytes)!=0){
            release(s);copy_error(error,capacity,"native property workspace allocation failed");return VNG_MEMORY;
        }
    }
    s->api=detail::native_api(s,granted);s->phase=detail::Phase::attach;
    vng_status status=VNG_BACKEND_ERROR;
    try{status=s->module.attach(s->user,&s->api);}
    catch(...){copy_error(s->error,sizeof(s->error),"native attach threw an exception");}
    s->phase=detail::Phase::idle;
    if(status!=VNG_OK){
        callback_failure(s,status);copy_error(error,capacity,s->error);release(s);return VNG_BACKEND_ERROR;
    }
    s->error[0]=0;*out=s;return VNG_OK;
}
vng_status native_session_tick(NativeSession *s,uint64_t delta_ns){
    if(!s||!delta_ns)return VNG_INVALID;
    if(!detail::owner(s)||s->phase!=detail::Phase::idle)return VNG_BAD_STATE;
    if(s->faulted)return VNG_FAULTED;
    s->error[0]=0;s->phase=detail::Phase::tick;
    vng_status result=VNG_BACKEND_ERROR;
    try{result=s->module.tick(s->user,&s->api,delta_ns);}
    catch(...){copy_error(s->error,sizeof(s->error),"native tick threw an exception");}
    s->phase=detail::Phase::idle;
    if(result!=VNG_OK){
        s->faulted=true;callback_failure(s,result);return VNG_BACKEND_ERROR;
    }
    s->error[0]=0;return VNG_OK;
}
vng_status native_session_close(NativeSession *s){
    if(!s)return VNG_OK;
    if(!detail::owner(s)||s->phase!=detail::Phase::idle)return VNG_BAD_STATE;
    s->phase=detail::Phase::detach;
    vng_status result=VNG_OK;
    try{s->module.detach(s->user,&s->api);}catch(...){result=VNG_BACKEND_ERROR;}
    release(s);return result;
}
vng_status native_session_entity(NativeSession *s,ecs::EcsEntity e,vng_entity *out){
    if(!s||!out)return VNG_INVALID;
    if(!detail::owner(s)||s->phase!=detail::Phase::idle)return VNG_BAD_STATE;
    if(s->faulted)return VNG_FAULTED;
    if(!ecs::ecs_alive(schema::registry_world(s->db),e))return VNG_STALE;
    *out={s->id,e.index,e.generation};return VNG_OK;
}
const char *native_session_error(const NativeSession *s){return detail::owner(s)?s->error:"invalid native session or owner thread";}
} // namespace veingine::ecsdb
