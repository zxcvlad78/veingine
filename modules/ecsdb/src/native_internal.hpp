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
    pthread_t owner{};
    uint64_t id{};
    vng_native_module_v1 module{};
    vng_ecsdb_api_v1 api{};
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
vng_ecsdb_api_v1 native_api(NativeSession *,uint32_t capabilities);
}
}
