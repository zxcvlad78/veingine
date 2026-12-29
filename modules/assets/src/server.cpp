#include "veingine/memory/checked_size.hpp"
#include "veingine/memory/byte_range.hpp"
#include "veingine/algorithm/mix64.hpp"
#include "veingine/algorithm/identity.hpp"
#include "internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace veingine::assets {
namespace detail {
bool owner(const AssetServer *s) {
    return s && threading::same_thread(s->owner_thread,threading::current_thread()) && !s->callback;
}
} // namespace detail
namespace {
using detail::none;
static uint64_t next_owner;
using detail::lookup;
using detail::valid_type;
uint64_t key_hash(const char *key, size_t n, uint32_t type, uint64_t variant, bool memory) {
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<uint8_t>(key[i]);
        h *= UINT64_C(0x100000001b3);
    }
    h ^= variant;
    h *= UINT64_C(0x100000001b3);
    h ^= type;
    h *= UINT64_C(0x100000001b3);
    h ^= memory;
    return algorithm::splitmix64_finalize(h);
}
uint32_t key_slot(const AssetServer *s, uint64_t hash, size_t length, uint32_t type, uint64_t variant,
                  bool memory) {
    const uint32_t mask = s->hash_capacity - 1;
    uint32_t i = uint32_t(hash) & mask;
    while (s->table[i]) {
        const uint32_t id = s->table[i] - 1;
        const auto &m = s->meta[id];
        if (m.hash == hash && m.length == length && m.variant == variant && m.memory == memory &&
            s->slots[id].type == type && !memcmp(detail::metadata_key(m), s->scratch, length))
            break;
        i = (i + 1) & mask;
    }
    return i;
}
void unlink_key(AssetServer *s, uint32_t slot) {
    const uint32_t mask = s->hash_capacity - 1;
    uint32_t hole = uint32_t(s->meta[slot].hash) & mask;
    while (s->table[hole] != slot + 1)
        hole = (hole + 1) & mask;
    detail::index_remove(s->table,mask,hole,[&](uint32_t row){return uint32_t(s->meta[row].hash)&mask;});
}
void ready_changed(AssetServer *s,uint32_t slot,bool retired) {
    if(s->ready_revision)++s->ready_revision;
    auto &epoch=s->types[s->slots[slot].type-1].ready_revision;
    if(epoch)++epoch;
    if(s->dependencies)detail::dependency_changed(s,slot,retired);
}
bool destroy_value(AssetServer *s, uint32_t slot, void *value) {
    if (!value)
        return true;
    const auto &loader = s->types[s->slots[slot].type - 1].loader;
    if (!loader.destroy)
        return true;
    s->callback = true;
    bool ok = true;
    try {
        loader.destroy(value, loader.user);
    } catch (...) {
        // The native callback may have already released some external
        // resources. Never retry it; only reclaim engine-owned storage.
        ok = false;
        if (s->destroy_exceptions != UINT64_MAX)
            ++s->destroy_exceptions;
    }
    s->callback = false;
    return ok;
}
void retire(AssetServer *s, uint32_t id) {
    auto &slot = s->slots[id];
    auto &m = s->meta[id];
    unlink_key(s, id);
    if (slot.state == ASSET_READY)
        --s->ready;
    else if (slot.state == ASSET_FAILED)
        --s->failed;
    destroy_value(s, id, slot.value);
    detail::arena_clear_blocks(s,m.resident);
    if(!m.borrowed)detail::budget_free(s, m.key, m.length + 1);
    // Generation changes at final strong release (not deferred cleanup), so
    // a canceled job revived by key cannot resurrect any old handle.
    const uint32_t generation = slot.generation;
    slot = {};
    slot.generation = generation;
    slot.work = none;
    m = {};
    if (generation) {
        m.next = s->free_slot;
        s->free_slot = id;
    }
    --s->entries;
}
AssetStatus enqueue(AssetServer *s, uint32_t slot, const void *input, size_t size,
                    const FileMetadata *compare = nullptr) {
    if (s->free_work == none)
        return ASSET_LIMIT;
    uint8_t *copy = nullptr;
    if (s->meta[slot].memory && size) {
        AssetStatus status;
        copy = static_cast<uint8_t *>(detail::budget_alloc(s, size, &status));
        if (!copy)
            return status;
        memcpy(copy, input, size);
    }
    const uint32_t index = s->free_work;
    auto &w = s->work[index];
    s->free_work = w.next;
    w = {};
    if(auto *watch=detail::watch_work(s->watch,index)){
        *watch={};
        if(compare){watch->snapshot=*compare;watch->compare=true;}
    }
    w.active = true;
    w.slot = slot;
    w.input = copy;
    w.input_size = size;
    w.arena.server = s;
    s->slots[slot].work = index;
    ++s->pending;
    detail::sync_or_abort(threading::mutex_lock(&s->mutex));
    detail::queue_push(s->jobs, s->config.max_pending, index);
    detail::sync_or_abort(threading::condition_signal(&s->available));
    detail::sync_or_abort(threading::mutex_unlock(&s->mutex));
    return ASSET_OK;
}
void recycle_work(AssetServer *s, uint32_t index) {
    auto &w = s->work[index];
    detail::free_work_payload(s, w);
    w = {};
    w.next = s->free_work;
    s->free_work = index;
    --s->pending;
}
AssetStatus request(AssetServer *s, AssetTypeId type, const char *path, uint64_t variant, bool memory,
                    const void *bytes, size_t size, AssetHandle *out) {
    if (!s || !out)
        return ASSET_INVALID;
    if (!detail::owner(s) || s->stopping)
        return ASSET_BUSY;
    memory::ByteRange range{};
    if(!memory::array_range(out,1,&range)||!valid_type(s,type)||
       (!memory&&s->root_fd<0&&!s->pack)||(size&&!bytes))return ASSET_INVALID;
    if (size > s->config.max_source_bytes)
        return ASSET_LIMIT;
    size_t length;
    if (!detail::normalize_path(path,s->scratch,s->config.max_path_bytes,&length))
        return ASSET_INVALID;
    ++s->requests;
    const uint64_t hash = key_hash(s->scratch, length, type.index, variant, memory);
    const uint32_t bucket = key_slot(s, hash, length, type.index, variant, memory);
    if (s->table[bucket]) {
        const uint32_t id = s->table[bucket] - 1;
        auto &slot = s->slots[id];
        // Zero generation retires an exhausted slot forever. It may still
        // have a canceled pending job draining; don't reuse its identity.
        if (!slot.generation || slot.references == UINT32_MAX)
            return ASSET_LIMIT;
        if (!slot.references && slot.work != none)
            threading::atomic_store_release(s->work[slot.work].cancel_requested,0);
        ++slot.references;
        ++s->hits;
        *out = {s->owner, id, slot.generation};
        return ASSET_OK;
    }
    if (s->free_slot == none || s->free_work == none)
        return ASSET_LIMIT;
    // A mounted package owns its canonical TOC keys for the server lifetime.
    // Resolve each distinct packed key once; retain a borrowed entry rather
    // than allocate a duplicate name. Missing keys retain asynchronous IO
    // failure semantics; disk and memory requests still own their names.
    const auto *entry=!memory&&s->pack?asset_pack_find(s->pack,s->scratch):nullptr;
    AssetStatus status;
    char *key=nullptr;
    if(!entry){
        key=static_cast<char *>(detail::budget_alloc(s,length+1,&status));
        if(!key)return status;
        memcpy(key,s->scratch,length+1);
    }
    const uint32_t id = s->free_slot;
    auto &slot = s->slots[id];
    auto &meta = s->meta[id];
    s->free_slot = meta.next;
    const uint32_t generation = slot.generation;
    slot = {nullptr, generation, 1, type.index, none, 0, ASSET_LOADING, ASSET_OK, false, 0};
    meta = {key, length, hash, variant, nullptr, 0, memory, false};
    if(entry){meta.entry=entry;meta.borrowed=true;}
    s->table[bucket] = id + 1;
    ++s->entries;
    status = enqueue(s, id, bytes, size);
    if (status != ASSET_OK) {
        retire(s, id);
        return status;
    }
    *out = {s->owner, id, generation};
    return ASSET_OK;
}
AssetStatus reload(AssetServer *s, AssetHandle h, bool memory, const void *bytes, size_t size,
                   const FileMetadata *compare=nullptr) {
    if (!s)
        return ASSET_INVALID;
    if (!detail::owner(s) || s->stopping)
        return ASSET_BUSY;
    const auto *slot = lookup(s, h);
    if (!slot)
        return ASSET_STALE;
    if (memory != s->meta[h.slot].memory || (size && !bytes))
        return ASSET_INVALID;
    if (size > s->config.max_source_bytes || slot->revision == UINT64_MAX)
        return ASSET_LIMIT;
    if (slot->work != none || slot->pins)
        return ASSET_BUSY;
    return enqueue(s, h.slot, bytes, size,compare);
}
void set_error(Slot &slot,Metadata &meta,AssetError error){
    slot.last_status=error.status;
    slot.has_error_detail=error.detail!=0;
    meta.error_detail=error.detail;
}
void publish(AssetServer *s, uint32_t index) {
    auto &w = s->work[index];
    const uint32_t id = w.slot;
    auto &slot = s->slots[id];
    auto &meta = s->meta[id];
    if (!slot.references) {
        slot.work = none;
        recycle_work(s, index);
        retire(s, id);
        return;
    }
    if (w.skipped) {
        // Revival after a worker skipped an abandoned queued job: resubmit
        // the same work item, including its original memory input. No new
        // capacity or bytes are reserved.
        w.skipped = false;
        threading::atomic_store_release(w.cancel_requested,0);
        detail::sync_or_abort(threading::mutex_lock(&s->mutex));
        detail::queue_push(s->jobs, s->config.max_pending, index);
        detail::sync_or_abort(threading::condition_signal(&s->available));
        detail::sync_or_abort(threading::mutex_unlock(&s->mutex));
        return;
    }
    slot.work = none;
    const auto *watch=detail::watch_work(s->watch,index);
    if(watch&&watch->unchanged){
        detail::watch_published(s,id,watch);
        recycle_work(s,index);
        return;
    }
    const auto &loader = s->types[slot.type - 1].loader;
    AssetError result = w.result;
    AssetArena resident{s, nullptr, ASSET_OK};
    void *value = nullptr;
    if (result.status == ASSET_OK) {
        if (loader.finalize) {
            s->callback = true;
            try {
                result = loader.finalize(w.decoded, &resident, loader.user, &value);
            } catch (...) {
                result = {ASSET_CALLBACK_EXCEPTION, ASSET_CALLBACK_FINALIZE};
            }
            s->callback = false;
            if (result.status == ASSET_OK && !detail::arena_owns(&resident, value))
                result = {ASSET_FINALIZE, 0};
        } else {
            resident = w.arena;
            w.arena = {s, nullptr, ASSET_OK};
            value = w.decoded;
        }
    }
    set_error(slot,meta,result);
    if (result.status == ASSET_OK) {
        if (slot.state == ASSET_READY) {
            if (!destroy_value(s, id, slot.value))
                set_error(slot,meta,{ASSET_CALLBACK_EXCEPTION, ASSET_CALLBACK_DESTROY});
        } else {
            if (slot.state == ASSET_FAILED)
                --s->failed;
            ++s->ready;
        }
        detail::arena_clear_blocks(s,meta.resident);
        meta.resident = resident.head;
        resident.head = nullptr;
        slot.value = value;
        slot.state = ASSET_READY;
        ++slot.revision;
        ++s->publications;
        if(watch)detail::watch_published(s,id,watch);
        ready_changed(s,id,false);
    } else {
        if (value && detail::arena_owns(&resident, value))
            destroy_value(s, id, value);
        detail::arena_clear(&resident);
        if (slot.state != ASSET_READY && slot.state != ASSET_FAILED) {
            slot.state = ASSET_FAILED;
            ++s->failed;
        }
        ++s->failures;
    }
    recycle_work(s, index);
}
} // namespace

// Native terminal join; caller owns subsequent staging/resident cleanup.
static void stop_workers(AssetServer *s) {
    if (s->stopping)
        return;
    if (s->started) {
        detail::sync_or_abort(threading::mutex_lock(&s->mutex));
        s->stopping = true;
        detail::sync_or_abort(threading::condition_broadcast(&s->available));
        detail::sync_or_abort(threading::mutex_unlock(&s->mutex));
        for (uint32_t i = 0; i < s->started; ++i)
            detail::sync_or_abort(threading::thread_join(&s->workers[i]));
        s->started = 0;
    } else {
        s->stopping = true;
    }
}

static AssetStatus destroy_server(AssetServer *s) {
    bool ok = true;
    stop_workers(s);
    if (s->pending && s->work)
        for (uint32_t i = 0; i < s->config.max_pending; ++i)
            if (s->work[i].active)
                detail::free_work_payload(s, s->work[i]);
    if (s->entries && s->slots && s->meta)
        for (uint32_t i = 0; i < s->config.max_assets; ++i)
            if (detail::metadata_key(s->meta[i])) {
                if (!destroy_value(s, i, s->slots[i].value))
                    ok = false;
                detail::arena_clear_blocks(s,s->meta[i].resident);
                if(!s->meta[i].borrowed)detail::budget_free(s, s->meta[i].key, s->meta[i].length + 1);
            }
    if (s->completion_ready)
        detail::sync_or_abort(threading::condition_destroy(&s->completion));
    if (s->cond_ready)
        detail::sync_or_abort(threading::condition_destroy(&s->available));
    if (s->mutex_ready)
        detail::sync_or_abort(threading::mutex_destroy(&s->mutex));
    if (s->root_fd >= 0)
        close(s->root_fd);
    asset_pack_close(s->pack);
    detail::watch_destroy(s->watch);
    detail::dependency_destroy(s->dependencies);
    free(s->slots);
    free(s->meta);
    free(s->types);
    free(s->table);
    free(s->scratch);
    free(s->work);
    free(s->jobs.items);
    free(s->completed.items);
    free(s->workers);
    free(s);
    return ok ? ASSET_OK : ASSET_CALLBACK_EXCEPTION;
}

AssetServer *asset_server_create(const AssetConfig &cfg) {
    if (!cfg.max_assets || cfg.max_assets > UINT32_MAX / 2 || !cfg.max_types || cfg.max_types == UINT32_MAX ||
        !cfg.max_pending || cfg.max_pending > cfg.max_assets || !cfg.worker_count ||
        cfg.worker_count > cfg.max_pending || cfg.max_path_bytes < 2 || !cfg.max_source_bytes ||
        !cfg.max_payload_bytes || !cfg.arena_block_bytes || cfg.arena_initial_block_bytes > cfg.arena_block_bytes ||
        cfg.max_watches>cfg.max_assets || (cfg.max_watches&&!cfg.root))
        return nullptr;
    const uint32_t hash_capacity=detail::index_capacity(cfg.max_assets);
    if(!hash_capacity)return nullptr;
    size_t bytes = sizeof(AssetServer);
    if (!memory::account_bytes(bytes, cfg.max_assets, sizeof(Slot) + sizeof(Metadata)) ||
        !memory::account_bytes(bytes, cfg.max_types, sizeof(AssetTypeRecord)) ||
        !memory::account_bytes(bytes, hash_capacity, sizeof(uint32_t)) ||
        !memory::account_bytes(bytes, cfg.max_pending, sizeof(Work) + 2 * sizeof(uint32_t)) ||
        !memory::account_bytes(bytes, cfg.worker_count, sizeof(threading::Thread)) || !memory::account_bytes(bytes, cfg.max_path_bytes, 1) ||
        !detail::watch_account(bytes,cfg.max_watches,cfg.max_pending))
        return nullptr;
    auto *s = static_cast<AssetServer *>(calloc(1, sizeof(AssetServer)));
    if (!s)
        return nullptr;
    s->config = cfg;
    s->ready_revision = 1;
    s->config.root = nullptr;
    s->owner = algorithm::next_identity(next_owner);
    s->owner_thread = threading::current_thread();
    s->root_fd = -1;
    s->hash_capacity = hash_capacity;
    s->metadata_bytes = bytes;
    if (!s->owner) {
        // No other resources have been acquired yet.
        free(s);
        return nullptr;
    }
    if (cfg.root) {
        s->root_fd = open(cfg.root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (s->root_fd < 0) {
            // The root open failed before any other resource was acquired.
            free(s);
            return nullptr;
        }
    }
    s->watch=detail::watch_create(cfg.max_watches,cfg.max_pending);
    if(cfg.max_watches&&!s->watch){destroy_server(s);return nullptr;}
    s->slots = static_cast<Slot *>(calloc(cfg.max_assets, sizeof(Slot)));
    s->meta = static_cast<Metadata *>(calloc(cfg.max_assets, sizeof(Metadata)));
    s->types = static_cast<AssetTypeRecord *>(malloc(size_t(cfg.max_types) * sizeof(AssetTypeRecord)));
    s->table = static_cast<uint32_t *>(calloc(hash_capacity, sizeof(uint32_t)));
    s->scratch = static_cast<char *>(malloc(cfg.max_path_bytes));
    s->work = static_cast<Work *>(calloc(cfg.max_pending, sizeof(Work)));
    s->jobs.items = static_cast<uint32_t *>(malloc(size_t(cfg.max_pending) * sizeof(uint32_t)));
    s->completed.items = static_cast<uint32_t *>(malloc(size_t(cfg.max_pending) * sizeof(uint32_t)));
    s->workers = static_cast<threading::Thread *>(calloc(cfg.worker_count,sizeof(threading::Thread)));
    if (!s->slots || !s->meta || !s->types || !s->table || !s->scratch || !s->work || !s->jobs.items ||
        !s->completed.items || !s->workers) {
        destroy_server(s);
        return nullptr;
    }
    for (uint32_t i = 0; i < cfg.max_assets; ++i) {
        s->slots[i].generation = 1;
        s->slots[i].work = none;
        s->meta[i].next = i + 1 == cfg.max_assets ? none : i + 1;
    }
    for (uint32_t i = 0; i < cfg.max_pending; ++i)
        s->work[i].next = i + 1 == cfg.max_pending ? none : i + 1;
    if (threading::mutex_init(&s->mutex)) {
        destroy_server(s);
        return nullptr;
    }
    s->mutex_ready = true;
    if (threading::condition_init(&s->available)) {
        destroy_server(s);
        return nullptr;
    }
    s->cond_ready = true;
    if(threading::condition_init_monotonic(&s->completion)){
        destroy_server(s);
        return nullptr;
    }
    s->completion_ready=true;
    for (uint32_t i = 0; i < cfg.worker_count; ++i) {
        if (threading::thread_start(&s->workers[i],detail::worker,s)) {
            destroy_server(s);
            return nullptr;
        }
        ++s->started;
    }
    return s;
}
namespace {
AssetServer *mount_pack(const AssetConfig &cfg,AssetPack **source,AssetError *error){
    auto report=[&](AssetError result){if(error)*error=result;};
    auto *s=asset_server_create(cfg);
    if(!s){report({ASSET_MEMORY,0});return nullptr;}
    const size_t size=asset_pack_metadata_bytes(*source);
    if(size>SIZE_MAX-s->metadata_bytes){asset_server_destroy(s);report({ASSET_LIMIT,0});return nullptr;}
    s->pack=*source;s->metadata_bytes+=size;*source=nullptr;report({ASSET_OK,0});return s;
}
}
AssetServer *asset_server_create_packed(const AssetConfig &cfg,const char *path,const PackLimits &limits,AssetError *error){
    memory::ByteRange diagnostic{};
    if(error&&!memory::array_range(error,1,&diagnostic))return nullptr;
    auto report=[&](AssetError result){if(error)*error=result;};
    if(cfg.root||cfg.max_watches||limits.max_path_bytes!=cfg.max_path_bytes||limits.max_file_bytes>cfg.max_source_bytes){report({ASSET_INVALID,0});return nullptr;}
    AssetPack *pack{};
    const auto opened=asset_pack_open(path,limits,&pack);report(opened);
    if(opened.status!=ASSET_OK)return nullptr;
    auto *s=mount_pack(cfg,&pack,error);
    if(pack)asset_pack_close(pack);
    return s;
}
AssetServer *asset_server_create_from_pack(const AssetConfig &cfg,AssetPack **source,AssetError *error){
    memory::ByteRange input{},diagnostic{};
    if(error&&!memory::array_range(error,1,&diagnostic))return nullptr;
    auto report=[&](AssetError result){if(error)*error=result;};
    if(!source){report({ASSET_INVALID,0});return nullptr;}
    if(!memory::array_range(source,1,&input)||(error&&!memory::disjoint(input,diagnostic)))return nullptr;
    if(!*source||cfg.root||cfg.max_watches||cfg.max_path_bytes<2||!cfg.max_source_bytes){
        report({ASSET_INVALID,0});return nullptr;
    }
    // A native pre-opened TOC may have been parsed against larger limits.
    // Validate extents against this mount without retaining duplicate limits
    // or a second index; the ordinary path already validates them at parse.
    const uint32_t count=asset_pack_count(*source);
    for(uint32_t i=0;i<count;++i){
        const auto *entry=asset_pack_entry(*source,i);
        if(strlen(entry->key)>=cfg.max_path_bytes||entry->size>cfg.max_source_bytes){
            report({ASSET_LIMIT,0});return nullptr;
        }
    }
    return mount_pack(cfg,source,error);
}

const AssetPack *asset_server_pack(const AssetServer *s) { return s ? s->pack : nullptr; }

AssetStatus asset_server_quiesce(AssetServer *s) {
    if (!s)
        return ASSET_INVALID;
    if (!detail::owner(s))
        return ASSET_BUSY;
    stop_workers(s);
    // No worker can access a Work or resident dependency after joining.
    // Reclaim abandoned staging and detach every work slot before callers
    // release their dependent residents. A canceled reload must not defer
    // the old resident's destruction until after its dependency was unpinned.
    if (s->pending) {
        s->jobs.read=s->jobs.write=s->jobs.count=0;
        s->completed.read=s->completed.write=s->completed.count=0;
        for (uint32_t i=0;i<s->config.max_pending;++i) {
            if (!s->work[i].active)
                continue;
            const uint32_t id=s->work[i].slot;
            auto &slot=s->slots[id];
            slot.work=none;
            recycle_work(s,i);
            if (!slot.references) {
                retire(s,id);
                continue;
            }
            set_error(slot,s->meta[id],{ASSET_CANCELLED,0});
            if (slot.state==ASSET_LOADING) {
                slot.state=ASSET_FAILED;
                ++s->failed;
            }
        }
    }
    return ASSET_OK;
}
AssetStatus asset_server_destroy(AssetServer *s) {
    if (!s)
        return ASSET_INVALID;
    if (!detail::owner(s) || s->pinned_slots)
        return ASSET_BUSY;
    return destroy_server(s);
}
bool asset_server_can_mutate(const AssetServer *s){return detail::owner(s);}
AssetStatus asset_register(AssetServer *s, AssetLoader loader, AssetTypeId *out) {
    if (!s || !out || !loader.decode)
        return ASSET_INVALID;
    if (!detail::owner(s) || s->stopping)
        return ASSET_BUSY;
    memory::ByteRange range{};
    if(!memory::array_range(out,1,&range))return ASSET_INVALID;
    if (s->type_count == s->config.max_types)
        return ASSET_LIMIT;
    s->types[s->type_count] = {loader,1};
    *out = {s->owner, ++s->type_count};
    return ASSET_OK;
}
AssetStatus asset_request(AssetServer *s, AssetTypeId type, const char *path, uint64_t variant,
                          AssetHandle *out) {
    return request(s, type, path, variant, false, nullptr, 0, out);
}
AssetStatus asset_request_memory(AssetServer *s, AssetTypeId type, const char *key, uint64_t variant,
                                 const void *bytes, size_t size, AssetHandle *out) {
    return request(s, type, key, variant, true, bytes, size, out);
}
namespace detail {
void retire_last_reference(AssetServer *s,AssetHandle h,Slot &slot) {
    if(s->watch)detail::watch_remove(s,h.slot);
    if(slot.state==ASSET_READY)ready_changed(s,h.slot,true);
    // Every last release invalidates the lease immediately, including
    // while a worker still owns the slot's pending load.
    ++slot.generation;
    if(slot.work==none)retire(s,h.slot);
    else threading::atomic_store_release(s->work[slot.work].cancel_requested,1);
}
} // namespace detail
AssetStatus asset_reload(AssetServer *s, AssetHandle h) { return reload(s, h, false, nullptr, 0); }
AssetStatus asset_reload_memory(AssetServer *s, AssetHandle h, const void *bytes, size_t size) {
    return reload(s, h, true, bytes, size);
}
uint32_t asset_watch_poll(AssetServer *s,uint32_t max_checks){
    if(!detail::owner(s)||s->stopping||!s->watch)return 0;
    auto &w=*s->watch;
    if(max_checks>w.count)max_checks=w.count;
    uint32_t queued=0;
    while(max_checks&&s->free_work!=none){
        --max_checks;
        const auto &row=w.rows[w.cursor];
        if(++w.cursor==w.count)w.cursor=0;
        const auto &slot=s->slots[row.slot];
        const bool clean=slot.last_status==ASSET_OK||
            (slot.last_status==ASSET_CALLBACK_EXCEPTION&&s->meta[row.slot].error_detail==ASSET_CALLBACK_DESTROY);
        const auto *compare=row.known&&slot.state==ASSET_READY&&clean?&row.snapshot:nullptr;
        if(reload(s,{s->owner,row.slot,slot.generation},false,nullptr,0,compare)==ASSET_OK){
            ++queued;if(w.submitted!=UINT64_MAX)++w.submitted;
        }
    }
    return queued;
}
AssetStatus asset_wait_completion(AssetServer *s,uint32_t milliseconds){
    if(!s||milliseconds==UINT32_MAX)return ASSET_INVALID;
    if(!detail::owner(s)||s->stopping)return ASSET_BUSY;
    if(!s->pending)return ASSET_BUSY;
    detail::sync_or_abort(threading::mutex_lock(&s->mutex));
    if(!s->completed.count&&milliseconds){
        s->completion_waiting=true;
        const int error=threading::condition_wait_for(&s->completion,&s->mutex,milliseconds);
        s->completion_waiting=false;
        if(error!=ETIMEDOUT)detail::sync_or_abort(error);
    }
    const auto status=s->completed.count?ASSET_OK:ASSET_BUSY;
    detail::sync_or_abort(threading::mutex_unlock(&s->mutex));
    return status;
}
uint32_t asset_pump(AssetServer *s, uint32_t max_results) {
    if (!detail::owner(s) || s->stopping)
        return 0;
    uint32_t count = 0;
    // No pending or completed work implies no queue lock on idle frames.
    // pending is owner-local; workers cannot transition zero to nonzero.
    while (count < max_results && s->pending) {
        detail::sync_or_abort(threading::mutex_lock(&s->mutex));
        const uint32_t index =
            s->completed.count ? detail::queue_pop(s->completed, s->config.max_pending) : none;
        detail::sync_or_abort(threading::mutex_unlock(&s->mutex));
        if (index == none)
            break;
        publish(s, index);
        ++count;
    }
    return count;
}
} // namespace veingine::assets
