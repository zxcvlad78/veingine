#pragma once
#include "veingine/physics/components.hpp"
#include "veingine/schema/asset_reference.hpp"
namespace veingine::physics {
// Cold preparation of authored file/packed collider sources. Expected type
// is the exact CPU loader configured for that physics world, not a render
// mesh type. The caller owns the returned lease; the ECS source borrows it.
schema::AssetReferenceResult collider_source_request(const assets::AssetKindCatalog *,
    const MeshColliderSource3D &,assets::AssetTypeId expected,schema::AssetReferenceLease *);
schema::AssetReferenceResult collider_source_request(const assets::AssetKindCatalog *,
    const ChainColliderSource2D &,assets::AssetTypeId expected,schema::AssetReferenceLease *);
// Publish only the validated current candidate into a caller-owned source.
// No old lease is released (several ECS sources may share one owned lease).
// Caller commits ECS mutation and releases its old lease when no longer used.
schema::AssetReferenceResult collider_source_bind(const assets::AssetKindCatalog *,
    MeshColliderSource3D *,assets::AssetTypeId expected,const schema::AssetReferenceLease &);
schema::AssetReferenceResult collider_source_bind(const assets::AssetKindCatalog *,
    ChainColliderSource2D *,assets::AssetTypeId expected,const schema::AssetReferenceLease &);
} // namespace veingine::physics
