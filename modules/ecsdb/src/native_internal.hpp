#pragma once
#include "veingine/ecsdb/native.hpp"
#include "veingine/ecsdb/native_plugin.h"
#include <pthread.h>

namespace veingine::ecsdb {
namespace detail {
enum class Phase:uint8_t {idle,attach,tick,detach,release};
struct OwnedNativeCode {
    void *library{};
    void (*destroy)(void *){}; // set only after successful creation
};
}
struct NativeSession {
    const Database *db{};
    Draft *draft{};
    void *scratch{};
    ecs::EcsComponent *query_types{};
    pthread_t owner{};
    uint64_t id{};
    vng_native_module_v1 module{};
    vng_ecsdb_api_v2 api{};
    void *user{};
    detail::OwnedNativeCode owned{};
    detail::Phase phase{};
    bool faulted{};
    char error[256]{};
};
namespace detail {
bool owner(const NativeSession *);
bool native_request_valid(const Database *,uint32_t granted,NativeSession **out);
bool native_module_valid(const vng_native_module_v1 &,uint32_t granted);
void native_error_copy(char *,size_t,const char *);
// Always consumes the owned state/library, even on failure. Static callers
// supply an empty owner. The session remains alive while cleanup code runs.
vng_status native_session_open_owned(const Database *,const vng_native_module_v1 &,
    uint32_t granted,void *user,OwnedNativeCode,NativeSession **out,char *error,size_t capacity);
vng_status release_native_code(OwnedNativeCode *,void *user);
// Trusted platform loader used by native and managed plugin entry points.
#if defined(_WIN32)
using PlatformChar=wchar_t;
#else
using PlatformChar=char;
#endif
// Allocated output owned by caller, output unchanged on failure.
vng_status platform_text(const char *,PlatformChar **out);
vng_status regular_file_path(const char *,PlatformChar **out);
vng_status library_open(const char *,void **out,char *error,size_t capacity);
void *library_symbol(void *library,const char *name,char *error,size_t capacity);
vng_status library_failure(OwnedNativeCode &,vng_status,char *error,size_t capacity);
vng_status plugin_start(const Database *,const vng_native_plugin_v1 *,uint32_t granted,
    const void *configuration,size_t bytes,OwnedNativeCode,NativeSession **out,char *error,size_t capacity);
// Thread-local scope rejects host/module API reentry into other sessions too.
extern thread_local NativeSession *native_query_scope;
// Shared admission/diagnostics for the native table and query implementation.
NativeSession *active(void *);
vng_status error(NativeSession &,vng_status,const char *);
vng_status success(NativeSession &);
vng_status status_from_ecs(ecs::EcsStatus);
vng_status permit(NativeSession &,uint32_t capability,bool mutation=false);
extern "C" vng_status native_query(void *,const vng_query_v2 *,vng_query_visit_v2,void *);
vng_ecsdb_api_v2 native_api(NativeSession *,uint32_t capabilities);
}
}
