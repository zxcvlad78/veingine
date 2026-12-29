#include "veingine/memory/byte_range.hpp"
#include "internal.hpp"

namespace veingine::assets {
namespace {
using detail::none;
using detail::lookup;
}
AssetStatus asset_retain(AssetServer *s, AssetHandle h) {
    if (!s)
        return ASSET_INVALID;
    if (!detail::owner(s) || s->stopping)
        return ASSET_BUSY;
    const auto *slot = lookup(s, h);
    if (!slot)
        return ASSET_STALE;
    if (slot->references == UINT32_MAX)
        return ASSET_LIMIT;
    ++s->slots[h.slot].references;
    return ASSET_OK;
}
// The common non-final release stays local to the lease unit; call the
// server retirement path only when the last strong reference disappears.
static AssetStatus release_live_reference(AssetServer *s,AssetHandle h,Slot &slot){
    if(slot.references==slot.pins)return ASSET_INVALID;
    if(!--slot.references)detail::retire_last_reference(s,h,slot);
    return ASSET_OK;
}
static AssetStatus release_reference(AssetServer *s, AssetHandle h, const AssetTypeId *expected) {
    if (!s)
        return ASSET_INVALID;
    if (!detail::owner(s))
        return ASSET_BUSY;
    if (!lookup(s, h))
        return ASSET_STALE;
    auto &slot = s->slots[h.slot];
    if (expected && (expected->owner != s->owner || expected->index != slot.type))
        return ASSET_INVALID;
    return release_live_reference(s,h,slot);
}
AssetStatus asset_release(AssetServer *s, AssetHandle h) {
    return release_reference(s,h,nullptr);
}
AssetStatus asset_release_typed(AssetServer *s, AssetHandle h, AssetTypeId expected) {
    return release_reference(s,h,&expected);
}
static AssetStatus pin_live(AssetServer *s, Slot &slot) {
    if (slot.work!=none)
        return ASSET_BUSY;
    if (slot.state!=ASSET_READY || !slot.value)
        return ASSET_INVALID;
    if (slot.references==UINT32_MAX)
        return ASSET_LIMIT;
    ++slot.references;
    if (!slot.pins++)
        ++s->pinned_slots;
    return ASSET_OK;
}
AssetStatus asset_pin_ready(AssetServer *s, AssetHandle h, AssetTypeId expected,const void **out) {
    if (!s || !out)
        return ASSET_INVALID;
    if (!detail::owner(s) || s->stopping)
        return ASSET_BUSY;
    memory::ByteRange range{};
    if(!memory::array_range(out,1,&range))return ASSET_INVALID;
    if (!lookup(s,h))
        return ASSET_STALE;
    auto &slot=s->slots[h.slot];
    if (expected.owner!=s->owner || expected.index!=slot.type)
        return ASSET_INVALID;
    const auto status=pin_live(s,slot);
    if(status==ASSET_OK)*out=slot.value;
    return status;
}
static void drop_pin(AssetServer *s, Slot &slot) {
    if (!--slot.pins)
        --s->pinned_slots;
}
AssetStatus asset_pin_to_reference(AssetServer *s,AssetHandle h,AssetTypeId expected) {
    if(!s)return ASSET_INVALID;
    if(!detail::owner(s))return ASSET_BUSY;
    if(!lookup(s,h))return ASSET_STALE;
    auto &slot=s->slots[h.slot];
    if(!slot.pins||expected.owner!=s->owner||expected.index!=slot.type)return ASSET_INVALID;
    drop_pin(s,slot);
    return ASSET_OK;
}
static AssetStatus unpin_one(AssetServer *s,AssetHandle h) {
    if (!lookup(s,h))
        return ASSET_STALE;
    auto &slot=s->slots[h.slot];
    if (!slot.pins)
        return ASSET_INVALID;
    drop_pin(s,slot);
    return release_live_reference(s,h,slot);
}
AssetStatus asset_unpin(AssetServer *s,AssetHandle h) {
    if (!s)
        return ASSET_INVALID;
    if (!detail::owner(s))
        return ASSET_BUSY;
    return unpin_one(s,h);
}
AssetStatus asset_pin_ready_many(AssetServer *s,const AssetHandle *handles,uint32_t count,
                                 const void *tag,AssetPinned *out) {
    if(!s)return ASSET_INVALID;
    if(!detail::owner(s))return ASSET_BUSY;
    if(!count)return ASSET_OK;
    if(s->stopping)return ASSET_BUSY;
    memory::ByteRange input{},output{};
    if(!tag||!memory::array_range(handles,count,&input)||!memory::array_range(out,count,&output)||
       !memory::disjoint(input,output))return ASSET_INVALID;
    // Owner-local tentative counters, never publish results until every pin
    // succeeds. Each acquired slot already had a reference, so rollback
    // cannot retire a slot, run callbacks or change a payload revision.
    uint32_t i=0;
    for(;i<count;++i){
        const auto h=handles[i];
        AssetStatus status=ASSET_STALE;
        if(lookup(s,h)){
            auto &slot=s->slots[h.slot];
            status=s->types[slot.type-1].loader.type_tag==tag?pin_live(s,slot):ASSET_INVALID;
        }
        if(status!=ASSET_OK){
            while(i){
                auto &slot=s->slots[handles[--i].slot];
                --slot.references;
                drop_pin(s,slot);
            }
            return status;
        }
    }
    for(i=0;i<count;++i)out[i]={handles[i],s->slots[handles[i].slot].value};
    return ASSET_OK;
}
AssetStatus asset_unpin_many(AssetServer *s,const AssetPinned *pins,uint32_t count) {
    if(!s)return ASSET_INVALID;
    if(!detail::owner(s))return ASSET_BUSY;
    memory::ByteRange range{};
    if(!memory::array_range(pins,count,&range))return ASSET_INVALID;
    AssetStatus result=ASSET_OK;
    while(count){
        const auto status=unpin_one(s,pins[--count].handle);
        if(result==ASSET_OK&&status!=ASSET_OK)result=status;
    }
    return result;
}
} // namespace veingine::assets
