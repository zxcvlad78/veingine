#include "native_internal.hpp"
#include "veingine/ecsdb/managed.hpp"
#include "veingine/threading/sync.hpp"
#include <hostfxr.h>
#include <coreclr_delegates.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::ecsdb {
namespace {
using detail::native_error_copy;
using ManagedEntry=vng_status (*)(vng_native_plugin_v1 *,uint32_t);
// CoreCLR is process-owned; hostfxr must remain resident too. Otherwise a
// later dlopen loses the hostfxr state while hostpolicy/CoreCLR are still alive.
// This single permanent OS reference is not session memory. Serializes only
// cold hosting operations, never plugin entry, ECS callbacks or ticks.
constinit threading::Mutex runtime_mutex=VEINGINE_THREADING_MUTEX_INITIALIZER;
void *runtime_library{};
template<typename T> T symbol(void *library,const char *name,char *error,size_t capacity){
    void *raw=detail::library_symbol(library,name,error,capacity);T fn{};
    static_assert(sizeof(fn)==sizeof(raw));memcpy(&fn,&raw,sizeof(fn));return fn;
}
void runtime_error(char *out,size_t cap,const char *action,int32_t status){
    if(out&&cap)snprintf(out,cap,"%s (.NET status 0x%08x)",action,static_cast<uint32_t>(status));
}
// hostfxr returns zero on fresh success and one for the same initialized
// runtime. Different runtime properties (2) are not silently accepted.
bool compatible(int32_t status){return status==0||status==1;}
vng_status load_entry(detail::OwnedNativeCode &owned,const char_t *config,const char_t *assembly,
    const char_t *type,const char_t *method,ManagedEntry *entry,char *error,size_t cap){
    void *library=owned.library;
    if(runtime_library&&runtime_library!=library){native_error_copy(error,cap,"another hostfxr already owns the process runtime");return VNG_BAD_STATE;}
    const auto init=symbol<hostfxr_initialize_for_runtime_config_fn>(library,"hostfxr_initialize_for_runtime_config",error,cap);
    const auto get=symbol<hostfxr_get_runtime_delegate_fn>(library,"hostfxr_get_runtime_delegate",error,cap);
    const auto close=symbol<hostfxr_close_fn>(library,"hostfxr_close",error,cap);
    if(!init||!get||!close)return VNG_NOT_FOUND;
    hostfxr_handle context=nullptr;
    const hostfxr_initialize_parameters parameters{sizeof(hostfxr_initialize_parameters),nullptr,nullptr};
    const int32_t initialized=init(config,&parameters,&context);
    if(!compatible(initialized)||!context){
        if(context)close(context);
        runtime_error(error,cap,"managed runtime initialization failed or incompatible",initialized);return VNG_BACKEND_ERROR;
    }
    if(!runtime_library){runtime_library=library;owned.library=nullptr;}
    void *raw=nullptr;const int32_t got=get(context,hdt_load_assembly_and_get_function_pointer,&raw);
    const int32_t closed=close(context);
    if(got!=0||!raw){runtime_error(error,cap,"managed runtime delegate failed",got);return VNG_BACKEND_ERROR;}
    if(closed!=0){runtime_error(error,cap,"managed host context close failed",closed);return VNG_BACKEND_ERROR;}
    load_assembly_and_get_function_pointer_fn load{};static_assert(sizeof(load)==sizeof(raw));memcpy(&load,&raw,sizeof(raw));
    raw=nullptr;const int32_t loaded=load(assembly,type,method,UNMANAGEDCALLERSONLY_METHOD,nullptr,&raw);
    if(loaded!=0||!raw){runtime_error(error,cap,"managed assembly entry failed",loaded);return VNG_BACKEND_ERROR;}
    static_assert(sizeof(*entry)==sizeof(raw));memcpy(entry,&raw,sizeof(raw));return VNG_OK;
}
}
vng_status native_session_open_managed(const Database *db,const ManagedPlugin &plugin,
    uint32_t granted,const void *configuration,size_t bytes,NativeSession **out,char *error,size_t cap){
    native_error_copy(error,cap,"");
    if(!detail::native_request_valid(db,granted,out)||(bytes&&!configuration)||!plugin.type||!*plugin.type||!plugin.method||!*plugin.method){
        native_error_copy(error,cap,"invalid managed plugin request");return VNG_INVALID;
    }
    detail::PlatformChar *config=nullptr,*assembly=nullptr,*type=nullptr,*method=nullptr;
    detail::OwnedNativeCode owned{};ManagedEntry entry=nullptr;
    vng_status status=detail::regular_file_path(plugin.runtime_config_path,&config);
    if(status==VNG_OK)status=detail::regular_file_path(plugin.assembly_path,&assembly);
    if(status==VNG_OK)status=detail::platform_text(plugin.type,&type);
    if(status==VNG_OK)status=detail::platform_text(plugin.method,&method);
    if(status!=VNG_OK){
        native_error_copy(error,cap,"managed configuration/assembly requires an absolute regular file and valid entry strings");
    }else{
        status=detail::library_open(plugin.hostfxr_path,&owned.library,error,cap);
        if(status==VNG_OK){
            const int lock=threading::mutex_lock(&runtime_mutex);
            if(lock){
                if(error&&cap)snprintf(error,cap,"managed runtime mutex acquisition failed (%d)",lock);
                status=VNG_BACKEND_ERROR;
            }else{
                static_assert(sizeof(detail::PlatformChar)==sizeof(char_t));
                status=load_entry(owned,reinterpret_cast<const char_t *>(config),reinterpret_cast<const char_t *>(assembly),
                    reinterpret_cast<const char_t *>(type),reinterpret_cast<const char_t *>(method),&entry,error,cap);
                threading::require_sync(threading::mutex_unlock(&runtime_mutex),"managed runtime");
            }
        }
    }
    free(method);free(type);free(assembly);free(config);
    if(status!=VNG_OK)return detail::library_failure(owned,status,error,cap);
    vng_native_plugin_v1 descriptor{};
    // Managed entry must catch managed exceptions internally; no exception
    // is permitted to cross either language boundary.
    status=entry(&descriptor,sizeof(descriptor));
    if(status!=VNG_OK){
        if(error&&cap)snprintf(error,cap,"managed descriptor entry failed (status %u)",status);
        return detail::library_failure(owned,VNG_BACKEND_ERROR,error,cap);
    }
    return detail::plugin_start(db,&descriptor,granted,configuration,bytes,owned,out,error,cap);
}
}
