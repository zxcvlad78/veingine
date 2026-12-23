#pragma once
#include "veingine/assets/server.hpp"
#include <SDL3/SDL.h>
#include <stdio.h>

namespace veingine::examples::veinbash {
// Blocking, bounded startup only, before borrowed world data is published.
inline bool asset_ready(assets::AssetServer *server, assets::AssetHandle handle) {
    constexpr uint64_t timeout_ms = 5000;
    const auto start = SDL_GetTicks();
    while (SDL_GetTicks() - start < timeout_ms) {
        assets::asset_pump(server, 8);
        assets::AssetInfo info{};
        if (assets::asset_info(server, handle, &info) != assets::ASSET_OK) return false;
        if (!info.pending) return info.state == assets::ASSET_READY;
        SDL_Delay(1);
    }
    return false;
}
inline bool request_ready(assets::AssetServer *server, assets::AssetTypeId type, const char *path,
                          assets::AssetHandle *out, uint64_t variant = 0) {
    if (assets::asset_request(server, type, path, variant, out) != assets::ASSET_OK ||
        !asset_ready(server, *out)) {
        fprintf(stderr, "Asset unavailable: %s\n", path);
        return false;
    }
    return true;
}
} // namespace veingine::examples::veinbash
