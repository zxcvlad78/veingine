#pragma once
#include "veingine/assets/server.hpp"
namespace veingine::assets {

// Portable ASCII resource kind grammar; same grammar used by schema
// asset:KIND fields. Length excludes the terminator.
bool asset_kind_key_valid(const char *,size_t);

// A consumer selects an explicit native loader for each portable kind.
// The exact registered type, native tag and loader context must agree.
// Independent catalogs may map the same kind to different registered types
// (e.g. CPU collision mesh and GPU presentation mesh in one AssetServer).
struct AssetKindBinding {
    const char *kind;
    AssetTypeId type;
    const void *type_tag;
    const void *loader_context; // exact, including nullptr
};
struct AssetKindCatalog;
// Immutable, sorted, owns copied kind keys but not loaders or asset leases.
// max_key_bytes is aggregate bytes including terminators. Failure leaves
// *out untouched. Catalogs borrow the server; destroy them before the server.
// Creation is a cold owner/read-only-phase operation (no concurrent registry mutation).
AssetStatus asset_kind_catalog_create(AssetServer *,const AssetKindBinding *,uint32_t count,
                                      size_t max_key_bytes,AssetKindCatalog **out);
void asset_kind_catalog_destroy(AssetKindCatalog *);
AssetServer *asset_kind_catalog_server(const AssetKindCatalog *);
size_t asset_kind_catalog_allocated_bytes(const AssetKindCatalog *);
// Cold lookup only; zero type means unknown or invalid key. No filename inference.
AssetTypeId asset_kind_catalog_find(const AssetKindCatalog *,const char *kind);

} // namespace veingine::assets
