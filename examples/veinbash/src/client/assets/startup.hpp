#pragma once
#include "veingine/assets/server.hpp"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

namespace veingine::examples::veinbash {
// Technical AssetServer startup queue/path bounds and wait deadline.
inline constexpr uint32_t startup_pending=8;
inline constexpr size_t startup_path_bytes=1024;
inline constexpr uint64_t startup_timeout_ms=5000;

inline void wait_startup_completion(assets::AssetServer *server,uint64_t start){
    const auto elapsed=SDL_GetTicks()-start;
    if(elapsed<startup_timeout_ms)
        assets::asset_wait_completion(server,uint32_t(startup_timeout_ms-elapsed));
}
// Blocking, bounded startup only, before borrowed world data is published.
// BUSY means the bounded wait expired, not that admission should be retried.
inline assets::AssetStatus wait_asset(assets::AssetServer *server,assets::AssetHandle handle,uint64_t start){
    do {
        const auto published=assets::asset_pump(server,startup_pending);
        assets::AssetInfo info{};
        const auto status=assets::asset_info(server,handle,&info);
        if(status!=assets::ASSET_OK)return status;
        if(!info.pending)return info.state==assets::ASSET_READY?assets::ASSET_OK:
            info.error.status==assets::ASSET_OK?assets::ASSET_INVALID:info.error.status;
        if(!published)wait_startup_completion(server,start);
    }while(SDL_GetTicks()-start<startup_timeout_ms);
    return assets::ASSET_BUSY;
}
inline bool asset_ready(assets::AssetServer *server,assets::AssetHandle handle){
    return wait_asset(server,handle,SDL_GetTicks())==assets::ASSET_OK;
}
// One synchronous request on an otherwise idle startup server. Copy the path
// before any mutation; only publish a successful retained handle to the caller.
// Failure releases just this request (including a cache hit), without retrying
// ambiguous LIMIT errors or overwriting an existing caller-owned lease.
inline bool request_ready(assets::AssetServer *server,assets::AssetTypeId type,const char *path,
                          assets::AssetHandle *out,uint64_t variant=0){
    if(!server||!path||!out||out->generation||assets::asset_stats(server).pending)return false;
    const size_t size=strnlen(path,startup_path_bytes);
    if(!size||size==startup_path_bytes)return false;
    char key[startup_path_bytes];memcpy(key,path,size+1);
    const auto start=SDL_GetTicks();assets::AssetHandle handle{};
    auto status=assets::asset_request(server,type,key,variant,&handle);
    if(status!=assets::ASSET_OK){fprintf(stderr,"Asset unavailable: %s (%u)\n",key,unsigned(status));return false;}
    status=wait_asset(server,handle,start);
    if(status==assets::ASSET_OK){*out=handle;return true;}
    if(status==assets::ASSET_BUSY)fprintf(stderr,"Asset startup timeout: %s\n",key);
    else fprintf(stderr,"Asset unavailable: %s (%u)\n",key,unsigned(status));
    assets::asset_release(server,handle);
    // A canceled worker may still be unwinding. Do not extend the deadline;
    // server destruction owns any remaining asynchronous cleanup.
    while(assets::asset_stats(server).pending&&SDL_GetTicks()-start<startup_timeout_ms)
        if(!assets::asset_pump(server,startup_pending))wait_startup_completion(server,start);
    return false;
}
} // namespace veingine::examples::veinbash
