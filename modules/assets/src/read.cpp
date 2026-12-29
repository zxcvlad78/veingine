#include "veingine/assets/read_pass.hpp"
#include "veingine/memory/byte_range.hpp"
#include "internal.hpp"
#include <string.h>

namespace veingine::assets {
namespace {
using detail::none;
using detail::lookup;
using detail::valid_type;
}
bool asset_type_valid(const AssetServer *s, AssetTypeId type) { return s && valid_type(s, type); }
bool asset_type_matches(const AssetServer *s, AssetTypeId type, const void *tag) {
    return tag && asset_type_valid(s, type) && s->types[type.index - 1].loader.type_tag == tag;
}
bool asset_type_matches_context(const AssetServer *s, AssetTypeId type, const void *tag, const void *user) {
    return asset_type_matches(s, type, tag) && s->types[type.index - 1].loader.user == user;
}
static const void *get_typed_ready(const AssetServer *s,AssetHandle h,AssetTypeId expected,
                                   const void *tag,uint64_t *revision,bool settled){
    const auto *slot=lookup(s,h);
    if(!slot||slot->state!=ASSET_READY||!slot->value||!tag||
       ((expected.owner||expected.index)&&(expected.owner!=s->owner||expected.index!=slot->type))||
       s->types[slot->type-1].loader.type_tag!=tag||
       (settled&&(slot->work!=none||slot->last_status!=ASSET_OK)))return nullptr;
    const auto value=slot->revision;
    if(!value)return nullptr;
    if(revision){
        memory::ByteRange range{};
        if(!memory::array_range(revision,1,&range))return nullptr;
        *revision=value;
    }
    return slot->value;
}
const void *asset_get_ready(const AssetServer *s,AssetHandle h,AssetTypeId expected,const void *tag,uint64_t *revision){
    return get_typed_ready(s,h,expected,tag,revision,false);
}
const void *asset_get_settled(const AssetServer *s,AssetHandle h,AssetTypeId expected,const void *tag,uint64_t *revision){
    return get_typed_ready(s,h,expected,tag,revision,true);
}
const void *asset_get(const AssetServer *s, AssetHandle h, AssetTypeId expected) {
    const auto *slot = lookup(s, h);
    return slot && expected.owner == s->owner && expected.index == slot->type && slot->state == ASSET_READY
               ? slot->value
               : nullptr;
}
AssetStatus asset_info(const AssetServer *s, AssetHandle h, AssetInfo *out) {
    memory::ByteRange range{};
    if(!memory::array_range(out,1,&range))return ASSET_INVALID;
    const auto *slot = lookup(s, h);
    if (!slot)
        return ASSET_STALE;
    *out = {
        slot->state, slot->work != none, slot->references, {s->owner, slot->type}, slot->revision,
        {slot->last_status,slot->has_error_detail?s->meta[h.slot].error_detail:0}};
    return ASSET_OK;
}
namespace {
bool matches_key(const AssetServer *s,AssetHandle h,AssetTypeId type,const char *key,size_t size,
                 uint64_t variant,bool file_only){
    const auto *slot=lookup(s,h);
    if(!slot||!valid_type(s,type)||slot->type!=type.index||!key)return false;
    const auto &m=s->meta[h.slot];
    return (!file_only||!m.memory)&&size==m.length&&variant==m.variant&&!memcmp(detail::metadata_key(m),key,size);
}
}
bool asset_matches_key(const AssetServer *s,AssetHandle h,AssetTypeId type,const char *key,size_t size,uint64_t variant){
    return matches_key(s,h,type,key,size,variant,false);
}
bool asset_matches_file_key(const AssetServer *s,AssetHandle h,AssetTypeId type,const char *key,size_t size,uint64_t variant){
    return matches_key(s,h,type,key,size,variant,true);
}
uint64_t asset_ready_revision(const AssetServer *s) { return s ? s->ready_revision : 0; }
uint64_t asset_type_ready_revision(const AssetServer *s,AssetTypeId type) {
    return asset_type_valid(s,type)?s->types[type.index-1].ready_revision:0;
}
uint32_t asset_pending_capacity(const AssetServer *s){return s?s->config.max_pending:0;}
uint32_t asset_worker_count(const AssetServer *s){return s?s->config.worker_count:0;}
AssetStats asset_stats(const AssetServer *s) {
    if (!s)
        return {};
    return {s->entries,
            s->pending,
            s->ready,
            s->failed,
            s->requests,
            s->hits,
            s->publications,
            s->failures,
            threading::atomic_load_relaxed(s->payload_bytes),
            threading::atomic_load_relaxed(s->payload_peak),
            s->metadata_bytes,
            s->destroy_exceptions};
}
} // namespace veingine::assets
