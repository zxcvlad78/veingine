#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/sync.hpp"
#include "veingine/threading/atomic.hpp"

namespace veingine::assets {

struct ArenaBlock;
struct AssetArena {
    AssetServer *server;
    ArenaBlock *head;
    AssetStatus status;
};
struct Slot {
    void *value;
    uint32_t generation, references, type, work, pins;
    AssetState state;
    AssetStatus last_status;
    bool has_error_detail; // exact optional cold diagnostic, including successful nonzero detail
    uint64_t revision; // hot typed ready reads, alongside handle/value
};
struct Metadata {
    union {char *key;const PackEntry *entry;}; // owned normalized key or borrowed immutable TOC entry
    size_t length;
    uint64_t hash, variant;
    // Live metadata owns the published block chain. Only free metadata is
    // linked through next; the two lifetimes never overlap.
    union {ArenaBlock *resident;uint32_t next;};
    int error_detail;
    bool memory,borrowed;
};
struct Work {
    uint32_t slot, next;
    threading::AtomicWord32 cancel_requested; // native atomic flag while queued/running
    bool active, skipped;
    uint8_t *input;
    size_t input_size;
    AssetArena arena;
    void *decoded;
    AssetError result;
};
struct Queue {
    uint32_t *items;
    uint32_t read, write, count;
};
struct AssetServer {
    AssetConfig config;
    uint64_t owner;
    threading::ThreadId owner_thread;
    int root_fd;
    AssetPack *pack;
    Slot *slots;
    Metadata *meta;
    AssetLoader *types;
    uint32_t *table;
    uint32_t hash_capacity, free_slot, type_count, pinned_slots; // owner-local count of slots with at least one pin
    char *scratch;
    Work *work;
    uint32_t free_work;
    Queue jobs, completed;
    threading::Thread *workers;
    uint32_t started;
    threading::Mutex mutex;
    threading::Condition available;
    bool mutex_ready, cond_ready, stopping, callback;
    mutable size_t payload_bytes, payload_peak; // logically const atomic stats reads
    size_t metadata_bytes;
    uint32_t entries, pending, ready, failed;
    uint64_t requests, hits, publications, failures, ready_revision, destroy_exceptions;
};
namespace detail {
inline constexpr uint32_t none = UINT32_MAX;
inline void sync_or_abort(int error){threading::require_sync(error,"assets");}
inline const char *metadata_key(const Metadata &m){return m.borrowed?m.entry->key:m.key;}
bool normalize_path(const char *,char *,size_t,size_t *);
bool valid_path_utf8(const char *,size_t);
inline bool ranges_overlap(const void *a, size_t an, const void *b, size_t bn) {
    if (!an || !bn)
        return false;
    const uintptr_t x = reinterpret_cast<uintptr_t>(a), y = reinterpret_cast<uintptr_t>(b);
    // Difference comparison avoids overflowing a pointer-sized end address.
    return x <= y ? y - x < an : x - y < bn;
}
enum class MeshInputFormat : uint8_t { unknown, native, obj };
MeshInputFormat mesh_input_format(const char *path);
bool owner(const AssetServer *);
void *budget_alloc(AssetServer *, size_t, AssetStatus *);
void budget_free(AssetServer *, void *, size_t);
void arena_clear_blocks(AssetServer *,ArenaBlock *&);
void arena_clear(AssetArena *);
bool arena_owns(const AssetArena *, const void *);
void queue_push(Queue &, uint32_t, uint32_t);
uint32_t queue_pop(Queue &, uint32_t);
void *worker(void *);
void free_work_payload(AssetServer *, Work &);
// Linux confined root-relative path walk, shared by worker and catalog.
int open_confined_path(int root, const char *path, uint64_t flags);
// Consumes an O_PATH descriptor (negative input preserves errno).
// Opens the pinned regular inode for data or returns -1 with errno.
int reopen_regular(int pinned);
} // namespace detail
} // namespace veingine::assets
