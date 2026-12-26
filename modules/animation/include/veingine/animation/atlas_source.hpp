#pragma once
#include "veingine/animation/atlas_player.hpp"
#include "veingine/schema/asset_reference.hpp"

namespace veingine::animation {
// Cold authored source; the runtime AtlasPlayer remains an independent hot
// ECS column. No native handle, frame table or controller state here.
struct AtlasSource {
    char path[192]{};
    uint64_t variant{};
};
// Canonical reflection for the sparse source and actual dense player.
// Player wire contains only time/clip/rate/loop/playing; derived handle,
// revision and sampled frame are reconstructed locally.
const schema::Schema &atlas_source_schema();
const schema::Schema &atlas_player_schema();
schema::AssetReferenceResult atlas_source_request(const assets::AssetKindCatalog *,
    const AtlasSource &,assets::AssetTypeId expected,schema::AssetReferenceLease *);
// Owner-thread cold binding to a caller-owned candidate. On success
// sample the current controls against the ready atlas at dt=0. Failure
// preserves every player field. The caller retains/releases all leases.
schema::AssetReferenceResult atlas_source_bind(const assets::AssetKindCatalog *,
    const AtlasSource &,assets::AssetTypeId expected,const schema::AssetReferenceLease &,
    AtlasPlayer *);
} // namespace veingine::animation
