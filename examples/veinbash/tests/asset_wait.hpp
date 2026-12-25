#pragma once
#include "veingine/assets/server.hpp"
#include <time.h>

namespace veinbash_test {
// Tests only: wait for explicit completion, bounded by a monotonic deadline.
inline bool wait_asset(veingine::assets::AssetServer *server, veingine::assets::AssetHandle handle,
                       veingine::assets::AssetInfo *info, uint32_t timeout_ms) {
    timespec start{}, now{};
    if (!info || clock_gettime(CLOCK_MONOTONIC, &start)) return false;
    for (;;) {
        veingine::assets::asset_pump(server, 1);
        if (veingine::assets::asset_info(server, handle, info) != veingine::assets::ASSET_OK) return false;
        if (!info->pending) return true;
        if (clock_gettime(CLOCK_MONOTONIC, &now)) return false;
        const int64_t elapsed_ns = (int64_t(now.tv_sec) - int64_t(start.tv_sec)) * 1000000000 +
                                   int64_t(now.tv_nsec) - int64_t(start.tv_nsec);
        if (elapsed_ns >= int64_t(timeout_ms) * 1000000) return false;
        const timespec pause{0, 1000000};
        nanosleep(&pause, nullptr);
    }
}
// Request one authored fixture asset and wait for its exact ready state.
inline bool request_ready_asset(veingine::assets::AssetServer *server,veingine::assets::AssetTypeId type,
                                const char *key,const void *bytes,size_t size,uint32_t timeout_ms,veingine::assets::AssetHandle *out){
    if(!out)return false;
    veingine::assets::AssetHandle handle{};veingine::assets::AssetInfo info{};
    const auto rc=bytes?veingine::assets::asset_request_memory(server,type,key,0,bytes,size,&handle):
                        veingine::assets::asset_request(server,type,key,0,&handle);
    if(rc!=veingine::assets::ASSET_OK||!wait_asset(server,handle,&info,timeout_ms)||info.state!=veingine::assets::ASSET_READY)return false;
    *out=handle;return true;
}
} // namespace veinbash_test
