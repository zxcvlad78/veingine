#pragma once
#include "veingine/animation/player.hpp"
#include "veingine/schema/asset_reference.hpp"

namespace veingine::animation {
// Optional cold authored source; one path/variant for all native projections.
// Independent catalogs may resolve the same kind to a CPU rig or GPU palette.
struct RigSource {
    char path[192]{};
    uint64_t variant{};
};
inline constexpr uint32_t rig_source_path_field=0;
const schema::Schema &rig_source_schema();
const schema::Schema &animation_player_schema();
// CPU rig request and staged dt=0 binding. Caller owns the lease; native
// handles and derived sample/revision are never part of the authored wire.
schema::AssetReferenceResult rig_source_request(const assets::AssetKindCatalog *,
    const RigSource &,assets::AssetTypeId,schema::AssetReferenceLease *);
schema::AssetReferenceResult rig_source_bind(const assets::AssetKindCatalog *,
    const RigSource &,assets::AssetTypeId,const schema::AssetReferenceLease &,AnimationPlayer *);
} // namespace veingine::animation
