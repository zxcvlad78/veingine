#pragma once
#include "veingine/assets/types.hpp"
#include "veingine/assets/file_io.hpp"
namespace veingine::assets {
struct AssetPack;
struct PackLimits {uint32_t max_entries;size_t max_table_bytes,max_path_bytes,max_file_bytes;uint64_t max_package_bytes;};
struct PackEntry {const char *key;uint64_t offset,size;uint32_t crc;};
// Immutable snapshot of a pinned regular file. Concurrent read-only operations
// allowed, caller must join readers before destroying.
// Chosen-path overload requires the native path backend (currently Linux).
#if !defined(VEINGINE_ASSETS_POSITIONED_PACK_ONLY)
AssetError asset_pack_open(const char *,const PackLimits &,AssetPack **);
#endif
// Path-free ingestion of a caller-admitted regular, noninheritable native
// positioned owner. Transfer ownership only on success (source becomes
// empty); on failure both source and output are unchanged. Caller must
// not close or modify the transferred handle. No path admission implied.
AssetError asset_pack_open_positioned(FilePositionedHandle *source,const PackLimits &,AssetPack **);
void asset_pack_close(AssetPack *);
uint32_t asset_pack_count(const AssetPack *);
size_t asset_pack_metadata_bytes(const AssetPack *);
const PackEntry *asset_pack_entry(const AssetPack *,uint32_t);
const PackEntry *asset_pack_find(const AssetPack *,const char *canonical_key);
AssetError asset_pack_read(const AssetPack *,const char *canonical_key,void *output,size_t size);
// Read an exact borrowed TOC entry from this live pack without another key
// lookup. Copies, foreign entries, and out-of-range pointers are rejected;
// caller must not keep an entry beyond the lifetime of its pack. Same pinned
// file snapshot, size and CRC verification as the key API.
AssetError asset_pack_read_entry(const AssetPack *,const PackEntry *,void *output,size_t size);
// Explicit manifest of canonical root-relative paths; no traversal or
// extraction. Existing destination is never replaced, even on failure.
#if !defined(VEINGINE_ASSETS_POSITIONED_PACK_ONLY)
AssetError asset_pack_write(const char *root,const char *destination,const char *const *keys,uint32_t count,const PackLimits &);
#endif
// Canonical key and immutable borrowed data for generated resources. Empty
// payload may have null data. The caller retains rows/keys/data unchanged
// throughout the synchronous writer; no temporary source files are used.
struct PackMemoryEntry {const char *key;const void *data;size_t size;};
// Exact complete wire size under the same key/order/byte-budget rules as
// the writer. Only keys and sizes are inspected; data may be null for
// planning. Output unchanged on failure.
AssetError asset_pack_memory_size(const PackMemoryEntry *,uint32_t count,const PackLimits &,uint64_t *out);
// Same deterministic native format and create-only atomic publication as
// disk input. Null nonempty payload is rejected before output creation.
#if !defined(VEINGINE_ASSETS_POSITIONED_PACK_ONLY)
AssetError asset_pack_write_memory(const char *destination,const PackMemoryEntry *,uint32_t count,const PackLimits &);
#endif
// Write deterministic bytes to a caller-admitted empty regular, exclusively
// controlled, noninheritable positioned temporary file. Borrow the reference;
// caller retains ownership on success/failure. Does not publish a name or
// replace/truncate existing content. Input validation precedes writes. I/O
// failure may leave partial bytes (discard the temporary); caller supplies
// any later atomic publication. Success includes native data flush and exact
// final length. No parent-directory persistence or path admission implied.
AssetError asset_pack_write_memory_positioned(FilePositionedHandle destination,const PackMemoryEntry *,
                                              uint32_t count,const PackLimits &);
}
