#pragma once
#include "veingine/assets/server.hpp"
#include <pthread.h>

namespace veingine::assets {

struct ArenaBlock;
struct AssetArena {
    AssetServer *server;
    ArenaBlock *head;
    AssetStatus status;
};
struct Slot {
    void *value;
    uint32_t generation, references, type, work;
    AssetState state;
    AssetError error;
};
struct Metadata {
    char *key;
    size_t length;
    uint64_t hash, variant, revision;
    AssetArena resident;
    uint32_t next;
    bool memory;
};
struct Work {
    uint32_t slot, next;
    bool active;
    bool cancel_requested, skipped; // cancel flag accessed atomically while queued/running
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
    pthread_t owner_thread;
    int root_fd;
    Slot *slots;
    Metadata *meta;
    AssetLoader *types;
    uint32_t *table;
    uint32_t hash_capacity, free_slot, type_count;
    char *scratch;
    Work *work;
    uint32_t free_work;
    Queue jobs, completed;
    pthread_t *workers;
    uint32_t started;
    pthread_mutex_t mutex;
    pthread_cond_t available;
    bool mutex_ready, cond_ready, stopping, callback;
    size_t payload_bytes, payload_peak, metadata_bytes;
    uint32_t entries, pending, ready, failed;
    uint64_t requests, hits, publications, failures;
};
namespace detail {
inline constexpr uint32_t none = UINT32_MAX;
enum class MeshInputFormat : uint8_t { unknown, native, obj };
MeshInputFormat mesh_input_format(const char *path);
bool owner(const AssetServer *);
void *budget_alloc(AssetServer *, size_t, AssetStatus *);
void budget_free(AssetServer *, void *, size_t);
void arena_clear(AssetArena *);
bool arena_owns(const AssetArena *, const void *);
void queue_push(Queue &, uint32_t, uint32_t);
uint32_t queue_pop(Queue &, uint32_t);
void *worker(void *);
void free_work_payload(AssetServer *, Work &);
} // namespace detail
} // namespace veingine::assets
