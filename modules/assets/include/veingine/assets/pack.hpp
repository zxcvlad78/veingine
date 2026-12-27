#pragma once
#include "veingine/assets/types.hpp"
namespace veingine::assets {
struct AssetPack;
struct PackLimits {uint32_t max_entries;size_t max_table_bytes,max_path_bytes,max_file_bytes;uint64_t max_package_bytes;};
struct PackEntry {const char *key;uint64_t offset,size;uint32_t crc;};
// Immutable snapshot of a pinned regular file. Concurrent read-only operations
// allowed, caller must join readers before destroying.
AssetError asset_pack_open(const char *,const PackLimits &,AssetPack **);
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
AssetError asset_pack_write(const char *root,const char *destination,const char *const *keys,uint32_t count,const PackLimits &);
}
