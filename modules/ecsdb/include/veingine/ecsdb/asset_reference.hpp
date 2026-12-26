#pragma once
#include "veingine/ecsdb/database.hpp"
#include "veingine/schema/asset_reference.hpp"
namespace veingine::ecsdb {
// Resolve a field of an entity's actual registered component directly; the
// database index selects a live registry entry. No portable handles, copied
// strings or second layout. Only for a registry bound to an ECS world.
// Owner-thread cold path; absent component is unassigned, dead entity stale.
// As for other ECS APIs, the entity handle must belong to this database world.
schema::AssetReferenceResult entity_asset_reference_request(const Database *,ecs::EcsEntity,
    uint32_t database_index,uint32_t property,const assets::AssetKindCatalog *,uint64_t variant,
    schema::AssetReferenceLease *,assets::AssetTypeId required={});
// Read the current field again before publication; failure leaves the native
// consumer and caller-owned lease unchanged. No reference is acquired here.
schema::AssetReferenceResult entity_asset_reference_ready(const Database *,ecs::EcsEntity,
    uint32_t database_index,uint32_t property,const assets::AssetKindCatalog *,uint64_t variant,
    const schema::AssetReferenceLease &,assets::AssetInfo *info=nullptr,assets::AssetTypeId required={});
} // namespace veingine::ecsdb
