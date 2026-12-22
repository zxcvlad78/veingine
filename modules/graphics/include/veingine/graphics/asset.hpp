#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/graphics/texture_array.hpp"
namespace veingine::graphics {
// GPU backend for the native texture format decoded by veingine::assets.
// Register a loader with caller-owned immutable settings; finalization on GL owner.
// Native pixel bytes are unchanged: color-space interpretation is explicit in
// format, and the resident Texture records that exact format.
struct TextureAssetSettings {
    TextureFormat format;
    TextureFilter filter;
    float alpha_cutoff{}; // fixed positive cutoff, or zero to disable
    bool alpha_cutoff_from_variant{}; // variant holds float bits; fixed cutoff must be zero
};
// Canonical variant for a cutoff in [0,1] with alpha_cutoff_from_variant enabled.
// Loader rejects invalid float bits and nonzero upper 32 bits.
uint64_t texture_alpha_cutoff_variant(float cutoff);
// Stable native identity tag for resident Texture payloads (not serialized).
const void *texture_asset_type_tag();
assets::AssetLoader texture_asset_loader(TextureAssetSettings *);
// Array loader consumes native LE width,height,layers + packed pixel data.
const void *texture_array_asset_type_tag();
assets::AssetLoader texture_array_asset_loader(TextureAssetSettings *);
} // namespace veingine::graphics
