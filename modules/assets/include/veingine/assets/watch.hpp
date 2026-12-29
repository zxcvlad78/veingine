#pragma once
#include "veingine/assets/types.hpp"

namespace veingine::assets {
struct AssetServer;

// Optional disk-source monitoring (AssetConfig.max_watches). Owner thread
// only; no new references, callbacks or extra worker threads. A watch can be
// added while an initial load is pending. The next successful publication
// supplies its baseline; a watch attached after publication starts with one
// full reload. Final release automatically removes the watch. Idempotent.
// Memory and mounted package entries cannot be watched; explicit reload is
// unchanged. Unwatch stops future scheduling; already admitted work
// completes through the normal pump/release protocol.
AssetStatus asset_watch(AssetServer *, AssetHandle);
AssetStatus asset_unwatch(AssetServer *, AssetHandle);

// Inspect at most max_checks distinct watched slots in round-robin order.
// Queue only admitted disk work; pinned/pending/exhausted entries are skipped.
// Returns number of jobs admitted, not number of changed files. No filesystem
// work on the caller thread. Host chooses cadence; call asset_pump normally.
// An unchanged native identity/size/mtime/ctime skips decode/finalize and
// publication. Metadata equality is not a content hash. After an IO/decode/
// finalize failure, retry on a subsequent check with a full load.
uint32_t asset_watch_poll(AssetServer *, uint32_t max_checks);

struct AssetWatchStats {
    uint32_t watched;
    uint64_t submitted, unchanged; // cumulative, saturating; since server creation
};
// Same owner/read-only-phase contract as asset_stats.
AssetWatchStats asset_watch_stats(const AssetServer *);
}
