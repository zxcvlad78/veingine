#pragma once
#include "veingine/animation/rig_source.hpp"
#include "veingine/renderer3d/skin.hpp"

namespace veingine::renderer3d {
// Same authored RigSource and portable kind, mapped by a second catalog to the
// native GPU palette loader (same server, distinct native type). No duplicate path.
schema::AssetReferenceResult skin_palette_source_request(const assets::AssetKindCatalog *,
    const animation::RigSource &,assets::AssetTypeId,schema::AssetReferenceLease *);
// Cold transactional bind. Both ready candidates must represent the same
// source fingerprint, known skeleton, and the actual resident mesh layout.
// Retain old leases until success; for transactional replacement request a
// distinct source/variant, not an in-place publication into a live handle.
// After in-place reload, revalidate before drawing; it cannot roll back a
// resource already published by AssetServer.
schema::AssetReferenceResult skin_source_bind(const assets::AssetKindCatalog *cpu,
    const assets::AssetKindCatalog *gpu,const animation::RigSource &,
    assets::AssetTypeId rig_type,const schema::AssetReferenceLease &rig,
    assets::AssetTypeId palette_type,const schema::AssetReferenceLease &palette,
    assets::AssetHandle mesh,animation::AnimationPlayer *,SkinRenderer *);
} // namespace veingine::renderer3d
