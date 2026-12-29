#include "veingine/memory/checked_size.hpp"
#include "watch.hpp"
#include "internal.hpp"
#include "veingine/algorithm/mix64.hpp"
#include <stdlib.h>

namespace veingine::assets::detail {
namespace {
uint32_t home(const WatchState &s,uint32_t slot){return uint32_t(algorithm::splitmix64_finalize(slot))&(s.capacity-1);}
uint32_t bucket(const WatchState &s,uint32_t slot){
    uint32_t pos=home(s,slot);
    while(s.index[pos]&&s.rows[s.index[pos]-1].slot!=slot)pos=(pos+1)&(s.capacity-1);
    return pos;
}
}
bool watch_account(size_t &bytes,uint32_t watches,uint32_t pending){
    if(!watches)return true;
    const uint32_t capacity=index_capacity(watches);
    return capacity&&memory::account_bytes(bytes,1,sizeof(WatchState))&&
        memory::account_bytes(bytes,capacity,sizeof(uint32_t))&&memory::account_bytes(bytes,watches,sizeof(WatchRecord))&&
        memory::account_bytes(bytes,pending,sizeof(WatchWork));
}
WatchState *watch_create(uint32_t watches,uint32_t pending){
    if(!watches)return nullptr;
    auto *s=static_cast<WatchState*>(calloc(1,sizeof(WatchState)));
    if(!s)return nullptr;
    s->capacity=index_capacity(watches);
    s->rows=static_cast<WatchRecord*>(calloc(watches,sizeof(WatchRecord)));
    s->index=static_cast<uint32_t*>(calloc(s->capacity,sizeof(uint32_t)));
    s->jobs=static_cast<WatchWork*>(calloc(pending,sizeof(WatchWork)));
    if(!s->rows||!s->index||!s->jobs){watch_destroy(s);return nullptr;}
    return s;
}
void watch_destroy(WatchState *s){
    if(!s)return;
    free(s->jobs);free(s->index);free(s->rows);free(s);
}
void watch_remove(AssetServer *server,uint32_t slot){
    auto *s=server->watch;
    if(!s)return;
    const uint32_t key=bucket(*s,slot);
    if(!s->index[key])return;
    const uint32_t pos=s->index[key]-1,last=--s->count;
    index_remove(s->index,s->capacity-1,key,[&](uint32_t row){return home(*s,s->rows[row].slot);});
    if(pos!=last){
        const auto moved=s->rows[last];
        s->index[bucket(*s,moved.slot)]=pos+1;
        s->rows[pos]=moved;
    }
    if(pos<s->cursor)s->cursor=pos;
    if(s->cursor>=s->count)s->cursor=0;
}
void watch_published(AssetServer *server,uint32_t slot,const WatchWork *work){
    auto *s=server->watch;
    if(!s||!work||!work->observed)return;
    if(work->unchanged&&s->unchanged!=UINT64_MAX)++s->unchanged;
    const uint32_t pos=s->index[bucket(*s,slot)];
    if(pos){auto &r=s->rows[pos-1];r.snapshot=work->snapshot;r.known=true;}
}
}
namespace veingine::assets {
namespace {
AssetStatus validate_watch(AssetServer *s,AssetHandle h,bool add){
    if(!s)return ASSET_INVALID;
    if(!detail::owner(s)||(add&&s->stopping))return ASSET_BUSY;
    if(!detail::lookup(s,h))return ASSET_STALE;
    // Creation admits watch storage only on a rooted disk server.
    if(!s->watch||s->meta[h.slot].memory)return ASSET_INVALID;
    return ASSET_OK;
}
}
AssetStatus asset_watch(AssetServer *s,AssetHandle h){
    const auto status=validate_watch(s,h,true);
    if(status!=ASSET_OK)return status;
    auto &w=*s->watch;
    const uint32_t key=detail::bucket(w,h.slot);
    if(w.index[key])return ASSET_OK;
    if(w.count==s->config.max_watches)return ASSET_LIMIT;
    w.rows[w.count]={{},h.slot,false};
    w.index[key]=++w.count;
    return ASSET_OK;
}
AssetStatus asset_unwatch(AssetServer *s,AssetHandle h){
    const auto status=validate_watch(s,h,false);
    if(status!=ASSET_OK)return status;
    detail::watch_remove(s,h.slot);
    return ASSET_OK;
}
AssetWatchStats asset_watch_stats(const AssetServer *s){
    return s&&s->watch?AssetWatchStats{s->watch->count,s->watch->submitted,s->watch->unchanged}:AssetWatchStats{};
}
}
