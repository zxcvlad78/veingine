#pragma once

#include <stddef.h>
#include <stdint.h>

namespace veingine::assets {

struct AssetCatalog;
// Build a snapshot of regular files relative to root; symlinks and special
// files are not followed. UTF-8 paths, bytewise lexicographic order.
// Root-relative candidates are confined using Linux openat2; a changed
// path detected during traversal fails the snapshot (not an atomic FS view).
// Root is depth 0; max_depth limits directory descent. max_path_bytes
// includes NUL. Any encountered limit or enumeration error fails the snapshot.
AssetCatalog *asset_catalog_create(const char *root, uint32_t max_files, uint32_t max_depth,
                                   size_t max_path_bytes, char *error, size_t capacity);
void asset_catalog_destroy(AssetCatalog *);
uint32_t asset_catalog_count(const AssetCatalog *);
// Borrowed array and each string remain stable until destroy.
const char *const *asset_catalog_paths(const AssetCatalog *);

} // namespace veingine::assets
