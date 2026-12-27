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
// Copy retained data into arena; return a fully initialized object in that arena.
// Server verifies top-level pointer ownership, not arbitrary nested pointers;
// loaders are trusted native code. No external handles or server calls on workers.
// Optional finalize runs on owner,
// receives the decoded object, and builds a separately owned resident object;
// copy all retained staging data (staging arena is freed after this callback).
// If arena-owned nonnull output is set on failure, destroy receives that object;
// otherwise finalize must clean up any external resources itself.
// Destroy (optional) releases external resources; arena memory is server-owned.
// C++ exceptions are contained at these callback boundaries. Decode/finalize
// failure does not publish; finalize must expose a cleanup-safe arena object
// before throwing if it has acquired external resources, or release them itself.
// Destroy is attempted once: if it throws, engine memory is reclaimed and the
// failure is diagnosed, but arbitrary partially released external state cannot
// be recovered or retried safely. Native code remains trusted, not sandboxed.
using AssetDecode = AssetError (*)(const AssetInput &, AssetArena *, void *user, void **out);
using AssetFinalize = AssetError (*)(const void *decoded, AssetArena *, void *user, void **out);
using AssetDestroy = void (*)(void *asset, void *user);
struct AssetLoader {
    AssetDecode decode;
    AssetFinalize finalize;
    AssetDestroy destroy;
    void *user; // immutable/thread-safe while registered; outlives server
    // Optional stable native token identifying the declared resident payload
    // type. A builtin resource consumer may require exact identity before
    // casting. Custom compatible loaders explicitly opt in to the same token.
    const void *type_tag{};
};

} // namespace veingine::assets
