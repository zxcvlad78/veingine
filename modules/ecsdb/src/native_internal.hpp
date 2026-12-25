#pragma once
#include "veingine/ecsdb/native.hpp"
#include <pthread.h>

namespace veingine::ecsdb {
namespace detail {
enum class Phase:uint8_t {idle,attach,tick,detach};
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
    detail::Phase phase{};
    bool faulted{};
    char error[256]{};
};
namespace detail {
bool owner(const NativeSession *);
vng_ecsdb_api_v1 native_api(NativeSession *,uint32_t capabilities);
}
}
