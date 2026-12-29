#pragma once
#include "veingine/assets/server.hpp"

namespace veingine::assets {

// Single ready-slot resolution with exact native tag and optional registered
// type. A zero type selects the tag; naturally aligned caller-owned revision
// storage is written only on success (null omits it).
// Same owner/read-only-phase lifetime as asset_get.
const void *asset_get_ready(const AssetServer *,AssetHandle,AssetTypeId,const void *tag,uint64_t *revision=nullptr);
// As above, but also rejects pending work and any unsuccessful last operation.
const void *asset_get_settled(const AssetServer *,AssetHandle,AssetTypeId,const void *tag,uint64_t *revision=nullptr);

// One bounded exact-handle lookup per contiguous group. Caller owns the
// server and leases; use only on its owner or immutable read phase, never
// concurrently with mutation or inside a loader callback. Returned pointers
// are borrowed, not pinned. Reusing the pass after sequential publication or
// final ready release invalidates the cached pointer/miss via ready_revision.
// A zero/exhausted server epoch disables reuse rather than aliasing a revision.
template<typename T> struct ReadyReadPass {
    const AssetServer *server{};
    AssetTypeId type{}; // exact registered type, or zero for tag-selected lookup
    const void *tag{};
    AssetHandle last{};
    const T *data{};
    uint64_t revision{},epoch{};
    uint32_t lookups{};
    bool resolved{};
};
// Caller-owned bounded working set for heterogeneous immutable traversals.
// Each bucket admits the first exact key in an epoch; colliding keys resolve
// normally, without evicting already admitted keys. No per-entity storage.
template<typename T> struct ReadyReadEntry {
    AssetHandle handle;
    const T *data;
    uint64_t revision,epoch;
};
template<typename T> struct ReadyReadWorkingSet {
    const AssetServer *server{};
    AssetTypeId type{};
    const void *tag{};
    ReadyReadEntry<T> *entries{};
    uint64_t revision{};
    uint32_t lookups{},mask{};
};
// Explicit bounded CPU scratch budget, independent of asset/entity count.
// 128 entries use 5 KiB on 64-bit platforms.
inline constexpr uint32_t dense_read_cache_entries=128;

namespace detail {
inline bool read_binding_valid(const AssetServer *server,AssetTypeId type,const void *tag){
    return server&&tag&&(!(type.owner||type.index)||asset_type_matches(server,type,tag));
}
inline bool read_handle_matches(AssetHandle a,AssetHandle b){
    return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;
}
// Captured epoch is only for one immutable traversal: caller obtains it from
// this live server and guarantees no publication or release until it ends.
template<typename T> const T *asset_read_ready_epoch(ReadyReadPass<T> &pass,AssetHandle handle,uint64_t epoch){
    if(!pass.server)return nullptr;
    if(epoch&&pass.epoch==epoch&&pass.resolved&&read_handle_matches(pass.last,handle))return pass.data;
    if(pass.lookups!=UINT32_MAX)++pass.lookups;
    pass.last=handle;pass.epoch=epoch;pass.data=nullptr;pass.revision=0;pass.resolved=true;
    pass.data=static_cast<const T *>(asset_get_ready(pass.server,handle,pass.type,pass.tag,&pass.revision));
    return pass.data;
}
template<typename T> const T *asset_read_ready_epoch(ReadyReadWorkingSet<T> &pass,AssetHandle handle,uint64_t epoch){
    if(!pass.server)return nullptr;
    auto &entry=pass.entries[handle.slot&pass.mask];
    if(epoch&&entry.epoch==epoch&&read_handle_matches(entry.handle,handle)){
        pass.revision=entry.revision;return entry.data;
    }
    if(pass.lookups!=UINT32_MAX)++pass.lookups;
    pass.revision=0;
    const auto *data=static_cast<const T *>(asset_get_ready(pass.server,handle,pass.type,pass.tag,&pass.revision));
    if(epoch&&entry.epoch!=epoch)entry={handle,data,pass.revision,epoch};
    return data;
}
} // namespace detail

// T must be the actual native payload identified by tag. With a fixed type,
// its tag is checked once at admission; the registry is immutable per type ID.
template<typename T> bool asset_read_begin(ReadyReadPass<T> *pass,const AssetServer *server,
    AssetTypeId type,const void *tag){
    if(!pass)return false;
    *pass={};
    if(!detail::read_binding_valid(server,type,tag))return false;
    pass->server=server;pass->type=type;pass->tag=tag;
    return true;
}
// Exclusive scratch storage must outlive the pass. Count is a nonzero power
// of two. Rebinding always invalidates every entry, including cached misses.
template<typename T> bool asset_read_begin(ReadyReadWorkingSet<T> *pass,const AssetServer *server,
    AssetTypeId type,const void *tag,ReadyReadEntry<T> *entries,uint32_t count){
    if(!pass)return false;
    *pass={};
    if(!entries||!count||(count&(count-1))||!detail::read_binding_valid(server,type,tag))return false;
    for(uint32_t i=0;i<count;++i)entries[i].epoch=0;
    pass->server=server;pass->type=type;pass->tag=tag;pass->entries=entries;pass->mask=count-1;
    return true;
}
// Sequential reads always recheck the epoch, even after a cached miss.
template<typename T> const T *asset_read_ready(ReadyReadPass<T> &pass,AssetHandle handle){
    return detail::asset_read_ready_epoch(pass,handle,asset_ready_revision(pass.server));
}
template<typename T> const T *asset_read_ready(ReadyReadWorkingSet<T> &pass,AssetHandle handle){
    return detail::asset_read_ready_epoch(pass,handle,asset_ready_revision(pass.server));
}
} // namespace veingine::assets
