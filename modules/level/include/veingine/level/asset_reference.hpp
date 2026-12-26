#pragma once
#include "veingine/level/document.hpp"
#include "veingine/schema/asset_reference.hpp"

namespace veingine::level {
// Indices in the Document's existing schema/field enumeration. No second
// authored descriptor; the builtin mesh binding is exposed by its owner.
struct AssetField { uint32_t schema, property; };
AssetField document_mesh_asset_field();
// Owner-thread, cold selection of an actual reflected ECS component field.
// Absent optional component is unassigned; missing object is stale.
// No mutation of document or history; success owns a native lease.
schema::AssetReferenceResult document_asset_reference_request(
    const Document *, ObjectId, AssetField, const assets::AssetKindCatalog *,
    uint64_t variant, schema::AssetReferenceLease *, assets::AssetTypeId required={});
// Re-read the current authored field, including after edit/undo/load.
// Success means the candidate still matches the current path and native type.
// The caller owns leases and decides when to publish a derived runtime handle.
schema::AssetReferenceResult document_asset_reference_ready(
    const Document *, ObjectId, AssetField, const assets::AssetKindCatalog *,
    uint64_t variant, const schema::AssetReferenceLease &, assets::AssetInfo *info=nullptr,
    assets::AssetTypeId required={});
} // namespace veingine::level
