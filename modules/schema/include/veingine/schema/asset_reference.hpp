#pragma once
#include "veingine/schema/schema.hpp"
#include "veingine/assets/kinds.hpp"
namespace veingine::schema {

// Native runtime lease only. Portable authored data remains the descriptor's
// text path + any separately authored variant. Do not copy/serialize a lease.
// Like AssetHandle, transfer ownership explicitly and release exactly once.
struct AssetReferenceLease {assets::AssetHandle handle{};assets::AssetTypeId type{};};
enum class AssetReferenceStatus:uint8_t {
    ok,unassigned,invalid_descriptor,invalid_path,unknown_kind,type_mismatch,
    invalid_lease,request_failed,waiting,load_failed,stale,key_mismatch
};
struct AssetReferenceResult {
    AssetReferenceStatus status{};
    assets::AssetError asset{}; // actual native error when applicable
};
// Owner-thread cold resolve/request. required={} accepts the catalog's exact
// native mapping; otherwise require the given owner/index. No implicit memory
// asset fallback. The output must be empty and remains unchanged on failure or
// unassigned. Success owns one ordinary AssetServer reference, potentially loading.
AssetReferenceResult asset_reference_request(const assets::AssetKindCatalog *,const Property &,
    const char *path,uint64_t variant,AssetReferenceLease *out,assets::AssetTypeId required={});
// Owner-thread or existing immutable read phase. Verify the current authored path/variant/type against the candidate lease
// and actual ready file/packed identity, prior to publication into a native
// consumer. A ready old revision during reload is valid. Info is unchanged
// on non-ok; no additional reference or raw payload pointer is returned.
AssetReferenceResult asset_reference_ready(const assets::AssetKindCatalog *,const Property &,
    const char *path,uint64_t variant,const AssetReferenceLease &,assets::AssetInfo *info=nullptr,
    assets::AssetTypeId required={});
// Owner-thread release. Release only the exact lease through this catalog's server. On success
// clear the lease. Empty is a no-op; foreign or stale is an error.
assets::AssetStatus asset_reference_release(const assets::AssetKindCatalog *,AssetReferenceLease *);

} // namespace veingine::schema
