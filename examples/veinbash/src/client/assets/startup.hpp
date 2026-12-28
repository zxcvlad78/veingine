#pragma once
#include "veingine/assets/server.hpp"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

namespace veingine::examples::veinbash {
// Technical AssetServer startup queue/path bounds and wait deadline.
inline constexpr uint32_t startup_pending=8;
inline constexpr size_t startup_path_bytes=1024;
inline constexpr uint32_t startup_timeout_ms=5000;

inline void wait_startup_completion(assets::AssetServer *server,uint64_t start,uint32_t timeout_ms){
    const auto elapsed=SDL_GetTicks()-start;
    if(elapsed<timeout_ms)
        assets::asset_wait_completion(server,uint32_t(timeout_ms-elapsed));
}
// Blocking, bounded startup only, before borrowed world data is published.
// BUSY means the bounded wait expired, not that admission should be retried.
inline assets::AssetStatus wait_asset(assets::AssetServer *server,assets::AssetHandle handle,uint64_t start,
                                      uint32_t timeout_ms=startup_timeout_ms){
    const auto capacity=assets::asset_pending_capacity(server);
    do {
        const auto published=assets::asset_pump(server,capacity);
        assets::AssetInfo info{};
        const auto status=assets::asset_info(server,handle,&info);
        if(status!=assets::ASSET_OK)return status;
        if(!info.pending)return info.state==assets::ASSET_READY?assets::ASSET_OK:
            info.error.status==assets::ASSET_OK?assets::ASSET_INVALID:info.error.status;
        if(!published)wait_startup_completion(server,start,timeout_ms);
    }while(SDL_GetTicks()-start<timeout_ms);
    return assets::ASSET_BUSY;
}
inline bool asset_ready(assets::AssetServer *server,assets::AssetHandle handle){
    return wait_asset(server,handle,SDL_GetTicks())==assets::ASSET_OK;
}
struct StartupAssetRequest {
    assets::AssetTypeId type;
    const char *path; // null explicitly omits this optional resource
    uint64_t variant{};
    assets::AssetHandle handle{};
};
// The caller owns stable request rows and path strings (not borrowed from an
// asset arena), and initial handle fields are zero. No unrelated work may
// already be pending. Each successful row owns exactly one reference, even
// duplicates; output rows are exposed to consumers only after success.
// Admit chunks derived from the native queue limit; each chunk shares one
// bounded deadline. A nonzero admission limit can reduce the native queue
// window for heavy decoded resources. No retries on ambiguous limits; every
// acquired row is released on failure, even from prior chunks/cache hits.
inline bool request_ready_group(assets::AssetServer *server,StartupAssetRequest *rows,uint32_t count,
                                uint32_t timeout_ms=startup_timeout_ms,uint32_t admission_limit=0){
    if(!server||!assets::asset_server_can_mutate(server)||(count&&!rows)||
       !timeout_ms||timeout_ms==UINT32_MAX||assets::asset_stats(server).pending)return false;
    const auto capacity=assets::asset_pending_capacity(server);
    if(!capacity)return false;
    const auto window=admission_limit&&admission_limit<capacity?admission_limit:capacity;
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];
        if(r.handle.owner||r.handle.slot||r.handle.generation)return false;
        if(!r.path)continue;
        const size_t size=strnlen(r.path,startup_path_bytes);
        if(!size||size==startup_path_bytes||!assets::asset_type_valid(server,r.type))return false;
    }
    const auto fail=[&](assets::AssetStatus status,const char *path,uint64_t start,bool waited){
        if(waited&&status==assets::ASSET_BUSY)fprintf(stderr,"Asset startup timeout: %s\n",path);
        else fprintf(stderr,"Asset unavailable: %s (%u)\n",path,unsigned(status));
        for(uint32_t i=count;i;){
            auto &r=rows[--i];
            if(r.handle.generation){
                const auto released=assets::asset_release(server,r.handle);
                if(released!=assets::ASSET_OK)fprintf(stderr,"Asset startup rollback: %s (%u)\n",r.path,unsigned(released));
                r.handle={};
            }
        }
        // A canceled worker may still be unwinding. Do not extend the
        // deadline; server destruction owns remaining asynchronous cleanup.
        while(assets::asset_stats(server).pending&&SDL_GetTicks()-start<timeout_ms)
            if(!assets::asset_pump(server,capacity))wait_startup_completion(server,start,timeout_ms);
        return false;
    };
    uint32_t begin=0;
    while(begin<count){
        const auto start=SDL_GetTicks();
        const uint32_t length=count-begin<window?count-begin:window;
        const uint32_t end=begin+length;
        for(uint32_t i=begin;i<end;++i){
            auto &r=rows[i];if(!r.path)continue;
            const auto status=assets::asset_request(server,r.type,r.path,r.variant,&r.handle);
            if(status!=assets::ASSET_OK)return fail(status,r.path,start,false);
        }
        for(uint32_t i=begin;i<end;++i){
            const auto &r=rows[i];if(!r.path)continue;
            const auto status=wait_asset(server,r.handle,start,timeout_ms);
            if(status!=assets::ASSET_OK)return fail(status,r.path,start,true);
        }
        begin=end;
    }
    return true;
}
// The single request retains the original borrowed-path convenience by
// copying into a bounded local buffer before the grouped helper mutates
// AssetServer; the caller's destination is untouched on failure.
inline bool request_ready(assets::AssetServer *server,assets::AssetTypeId type,const char *path,
                          assets::AssetHandle *out,uint64_t variant=0){
    if(!server||!path||!out||out->generation)return false;
    const size_t size=strnlen(path,startup_path_bytes);
    if(!size||size==startup_path_bytes)return false;
    char key[startup_path_bytes];memcpy(key,path,size+1);
    StartupAssetRequest row{type,key,variant,{}};
    if(!request_ready_group(server,&row,1))return false;
    *out=row.handle;return true;
}
} // namespace veingine::examples::veinbash
