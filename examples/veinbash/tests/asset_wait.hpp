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
} // namespace veinbash_test
