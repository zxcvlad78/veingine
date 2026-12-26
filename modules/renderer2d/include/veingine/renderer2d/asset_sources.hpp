#pragma once
#include "veingine/renderer2d/components.hpp"
#include "veingine/animation/atlas_source.hpp"

namespace veingine::renderer2d {
// Cold authored source; Sprite2D.texture is derived and is not on the wire.
struct SpriteTextureSource {
    char path[192]{};
    uint64_t variant{};
};
const schema::Schema &sprite_texture_source_schema();
const schema::Schema &sprite2d_schema();
schema::AssetReferenceResult sprite_texture_request(const assets::AssetKindCatalog *,
    const SpriteTextureSource &,assets::AssetTypeId expected,schema::AssetReferenceLease *);
// Owner-thread cold publication: only install a ready exact typed texture
// into the caller's current sprite. No lease acquisition/release here.
schema::AssetReferenceResult sprite_texture_bind(const assets::AssetKindCatalog *,
    const SpriteTextureSource &,assets::AssetTypeId expected,const schema::AssetReferenceLease &,Sprite2D *);
// For a texture/atlas pair, validate and sample both candidates on copies
// before writing either caller-owned component. No structural changes.
// The caller owns current/candidate leases; release the prior leases only
// after success. Both components are unchanged on pending/error/mismatch.
schema::AssetReferenceResult sprite_atlas_bind(const assets::AssetKindCatalog *,
    const SpriteTextureSource &,assets::AssetTypeId texture_type,const schema::AssetReferenceLease &texture,
    const animation::AtlasSource &,assets::AssetTypeId atlas_type,const schema::AssetReferenceLease &atlas,
    Sprite2D *,animation::AtlasPlayer *);
} // namespace veingine::renderer2d
