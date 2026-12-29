#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {

struct AssetServer;
struct PackLimits;
struct AssetPack;
struct AssetConfig {
    const char *root; // captured directory descriptor; null disables file I/O
                      // Linux openat2 + procfs required for path-confined disk reads
    uint32_t max_assets, max_types, max_pending, worker_count;
    size_t max_path_bytes, max_source_bytes, max_payload_bytes, arena_block_bytes;
    // Initial block reserve, at most arena_block_bytes. Zero starts with
    // actual demand; subsequent blocks grow geometrically up to the target.
    // Set to arena_block_bytes to preserve eager blocks for known workloads.
    size_t arena_initial_block_bytes{};
    // Optional disk-only watch set; see assets/watch.hpp. Zero allocates no
    // watch arrays. Opt-in reserves a dense set, bounded slot index and
    // pending-job observations (all included in metadata_bytes).
    uint32_t max_watches{};
};
// Single typed output storage is caller-owned, live and naturally aligned.
// Invalid declared alignment/extent is rejected before that output or
// associated reference/registration mutation; this is not allocation or
// address-mapping validation. Optional diagnostics may be null.
// One owner thread: requests, registry, reference counts, pump, destruction.
// Workers only perform IO+decode. Read-only get/info may run concurrently with
// each other if owner does not mutate server and has retained the handles.
AssetServer *asset_server_create(const AssetConfig &);
// Config root must be null; mount immutable package for ordinary requests.
AssetServer *asset_server_create_packed(const AssetConfig &,const char *,const PackLimits &,AssetError *error=nullptr);
// Mount an already parsed pack without reopening its path or duplicating
// its TOC. Success consumes the owner (*source=nullptr); failure leaves it
// unchanged. Actual retained keys and source extents must fit the config.
// Source owner storage and optional diagnostic must be disjoint; malformed
// diagnostic storage or overlapping outputs leaves both untouched.
// Existing readers/entry borrows must not outlive the resulting server.
AssetServer *asset_server_create_from_pack(const AssetConfig &,AssetPack **source,AssetError *error=nullptr);
// Borrow the immutable mounted TOC; null for an ordinary root/memory server.
// Valid until server destruction; no second archive or index is opened.
const AssetPack *asset_server_pack(const AssetServer *);
// Terminal owner-only shutdown preparation: stop and join every worker
// without publishing pending staging. Reclaims canceled staging, retires
// already-released entries and preserves live resident values/revisions.
// A canceled initial load is FAILED; a canceled reload retains READY and
// reports ASSET_CANCELLED. Idempotent; no new work/references are admitted.
// Existing read/release/unpin remain available after the join.
AssetStatus asset_server_quiesce(AssetServer *);
// Owner-only. Live immutable pins return ASSET_BUSY without stopping workers.
// ASSET_CALLBACK_EXCEPTION means teardown completed but one or
// more native destroy callbacks threw during teardown; do not retry on this
// pointer. ASSET_BUSY / ASSET_INVALID mean no destruction was performed.
// Native worker join/synchronization invariant failure after shutdown starts
// is diagnosed and fails-stop; never destroy loader context or worker-visible
// storage while the caller cannot prove every worker has joined.
AssetStatus asset_server_destroy(AssetServer *);
// Cold mutation admission, before a higher-level caller reads mutable ECS
// state. Requires a live server; false on foreign threads or in a callback.
bool asset_server_can_mutate(const AssetServer *);
AssetStatus asset_register(AssetServer *, AssetLoader, AssetTypeId *);
// Owner-local registry validation (same threading contract as get/info).
// Null tag never matches: untagged resources lack a declared native schema.
bool asset_type_valid(const AssetServer *, AssetTypeId);
bool asset_type_matches(const AssetServer *, AssetTypeId, const void *type_tag);
// Backend-bound payloads additionally require the same registered loader context.
bool asset_type_matches_context(const AssetServer *, AssetTypeId, const void *type_tag, const void *user);
AssetStatus asset_request(AssetServer *, AssetTypeId, const char *path, uint64_t variant, AssetHandle *);
// Memory input copied immediately, key uses same normalization but separate
// identity from disk. A matching live key/type/variant reuses existing data.
AssetStatus asset_request_memory(AssetServer *, AssetTypeId, const char *key, uint64_t variant,
                                 const void *bytes, size_t size, AssetHandle *);
AssetStatus asset_retain(AssetServer *, AssetHandle);
// Final release invalidates all prior handles immediately, even while a job
// drains. A key hit may revive the job with a new generation. Queued work
// skips or running work discards its result; callbacks aren't forcibly interrupted.
// Successful final release consumes the reference even if native destroy
// throws; the cleanup exception is counted in AssetStats.destroy_exceptions.
AssetStatus asset_release(AssetServer *, AssetHandle);
// As above, but also check the exact registered type before changing references.
AssetStatus asset_release_typed(AssetServer *, AssetHandle, AssetTypeId expected);
// Owner-thread immutable resident lease. Requires exact type, ready state and
// no in-flight load/reload; success owns one additional reference and prevents
// reload/reload_memory until matching unpin. The returned pointer and nested
// borrowed memory remain valid across other asset mutations/unrelated pumps.
// Out is untouched on failure. Destroy dependent consumers before unpin, and
// release all pins before destroying the server (otherwise ASSET_BUSY). Ordinary release cannot consume a pin.
AssetStatus asset_pin_ready(AssetServer *,AssetHandle,AssetTypeId expected,const void **out);
AssetStatus asset_unpin(AssetServer *,AssetHandle);
// Owner-only transfer of one exact immutable pin to an ordinary reference.
// Total references and resident revision do not change; the borrowed pinned
// pointer's lifetime ends. No allocation, no callback, no extra refcount slot.
AssetStatus asset_pin_to_reference(AssetServer *,AssetHandle,AssetTypeId expected);
// A group of immutable dependency leases sharing a declared native tag.
// No allocation, no partial acquisition, and results untouched on failure.
// Every occurrence (including duplicate handles) owns a separate pin.
// Input and output arrays must be caller-owned, naturally aligned, disjoint,
// and live throughout the call. Malformed count/alignment/extent/overlap
// is rejected before acquisition; count zero is an owner-only no-op.
// For context-bound payloads use exact typed pinning after checking context.
struct AssetPinned { AssetHandle handle; const void *value; };
AssetStatus asset_pin_ready_many(AssetServer *,const AssetHandle *,uint32_t count,
                                 const void *type_tag,AssetPinned *out);
// Caller-owned rows must be naturally aligned and remain live throughout
// this call, even if a final
// release retires every payload. Reverse acquisition order; consumes every
// valid pin and returns the first
// error. Foreign/reentrant callers consume none. Do not retry an admitted
// group after an error: its valid references have already been released.
AssetStatus asset_unpin_many(AssetServer *,const AssetPinned *,uint32_t count);

// Same handle; old ready resource remains accessible until successful pump.
// Failed decode/finalize preserves old revision. If destroying the old value
// throws after a successful reload, the new value is published and AssetInfo
// reports ASSET_CALLBACK_EXCEPTION / ASSET_CALLBACK_DESTROY. A second
// pending operation is BUSY.
AssetStatus asset_reload(AssetServer *, AssetHandle);
AssetStatus asset_reload_memory(AssetServer *, AssetHandle, const void *bytes, size_t size);
// Process at most max_results completed jobs on owner; never waits for a
// worker or disk. Finalize/destroy duration is loader-dependent; callbacks
// must be nonreentrant and execute on owner thread.
uint32_t asset_pump(AssetServer *, uint32_t max_results);
// Owner-only bounded readiness wait, without publishing or invoking a
// callback. ASSET_OK means at least one completed work item is available;
// ASSET_BUSY means no completion (including timeout/spurious wake/idle).
// Zero probes without waiting. UINT32_MAX is invalid. The caller pumps and
// rechecks asset state and its own overall deadline; normal frames need not wait.
AssetStatus asset_wait_completion(AssetServer *,uint32_t milliseconds);
// O(1), no heap allocation, string lookup or locks. Borrowed until next mutation.
const void *asset_get(const AssetServer *, AssetHandle, AssetTypeId expected);
AssetStatus asset_info(const AssetServer *, AssetHandle, AssetInfo *);
// Exact canonical key (not a lookup or normalization), including variant and
// native type. Works for a live memory or disk entry; caller selects the source.
bool asset_matches_key(const AssetServer *,AssetHandle,AssetTypeId,const char *,size_t,uint64_t variant);
// For portable file references, require the disk/packed identity as well.
// A memory entry with identical type/key/variant is a distinct asset.
bool asset_matches_file_key(const AssetServer *,AssetHandle,AssetTypeId,const char *,size_t,uint64_t variant);
// Configured maximum number of outstanding decode jobs. Immutable, zero
// for null. A caller can bound grouped admission without duplicating limits.
uint32_t asset_pending_capacity(const AssetServer *);
// Configured worker count, immutable and zero for null. A startup caller
// can choose a smaller outstanding window for heavy decoded staging.
uint32_t asset_worker_count(const AssetServer *);
// Owner or read-only phase, like get/info. Does not lock worker queues.
AssetStats asset_stats(const AssetServer *);
// Changes on publication or final release of a ready asset. Zero denotes
// an invalid server or an exhausted revision counter; never cache at zero.
uint64_t asset_ready_revision(const AssetServer *);
// Same invalidation events, scoped to the exact registered dynamic type.
// Zero is invalid/foreign/exhausted; never cache at zero. Wildcard native
// tag consumers must use the global epoch because tags may span types.
uint64_t asset_type_ready_revision(const AssetServer *,AssetTypeId);

template <typename T> struct TypedAssetHandle {
    AssetHandle handle;
    AssetTypeId type;
};
template <typename T> const T *asset_get(const AssetServer *server, TypedAssetHandle<T> handle) {
    return static_cast<const T *>(asset_get(server, handle.handle, handle.type));
}

} // namespace veingine::assets
