#pragma once
#include "veingine/assets/types.hpp"

namespace veingine::assets {

struct AssetArena;
// Monotonic staging/resident allocator. Pointers stay stable, alignment must
// be a nonzero power of two. Budget counts backing blocks. No free per object.
void *asset_allocate(AssetArena *, size_t size, size_t alignment);
AssetStatus asset_allocation_status(const AssetArena *);
struct AssetInput {
    const uint8_t *bytes;
    size_t size;
    const char *path; // normalized, borrowed for this call
    uint64_t variant;
};
// Decode may run concurrently with other jobs and receives a borrowed input.
// Copy retained data into arena; return pointer owned by that arena. No external
// handles or server mutations on workers. Optional finalize runs on owner,
// receives the decoded object, and builds a separately owned resident object.
// If nonnull output is set on finalize failure, destroy receives that object.
// Destroy (optional) releases external resources; arena memory is server-owned.
using AssetDecode = AssetError (*)(const AssetInput &, AssetArena *, void *user, void **out);
using AssetFinalize = AssetError (*)(const void *decoded, AssetArena *, void *user, void **out);
using AssetDestroy = void (*)(void *asset, void *user);
struct AssetLoader {
    AssetDecode decode;
    AssetFinalize finalize;
    AssetDestroy destroy;
    void *user; // immutable/thread-safe while registered; outlives server
};

} // namespace veingine::assets
