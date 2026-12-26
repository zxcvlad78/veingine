#pragma once
#include "veingine/assets/server.hpp"

namespace veingine::assets {

// Single ready-slot resolution with exact native tag and optional registered
// type. A zero type selects the tag; revision is written only on success.
// Same owner/read-only-phase lifetime as asset_get.
const void *asset_get_ready(const AssetServer *,AssetHandle,AssetTypeId,const void *tag,uint64_t *revision=nullptr);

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
// T must be the actual native payload identified by tag. With a fixed type,
// its tag is checked once at admission; the registry is immutable per type ID.
template<typename T> bool asset_read_begin(ReadyReadPass<T> *pass,const AssetServer *server,
    AssetTypeId type,const void *tag){
    if(!pass)return false;
    *pass={};
    if(!server||!tag||((type.owner||type.index)&&!asset_type_matches(server,type,tag)))return false;
    pass->server=server;pass->type=type;pass->tag=tag;
    return true;
}
template<typename T> const T *asset_read_ready(ReadyReadPass<T> &pass,AssetHandle handle){
    if(!pass.server)return nullptr;
    const auto epoch=asset_ready_revision(pass.server);
    if(epoch&&pass.epoch==epoch&&pass.resolved&&pass.last.owner==handle.owner&&
       pass.last.slot==handle.slot&&pass.last.generation==handle.generation)return pass.data;
    if(pass.lookups!=UINT32_MAX)++pass.lookups;
    pass.last=handle;pass.epoch=epoch;pass.data=nullptr;pass.revision=0;pass.resolved=true;
    pass.data=static_cast<const T *>(asset_get_ready(pass.server,handle,pass.type,pass.tag,&pass.revision));
    return pass.data;
}
} // namespace veingine::assets
