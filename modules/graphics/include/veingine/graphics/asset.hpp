#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/graphics/texture.hpp"
namespace veingine::graphics {
// GPU backend for the native texture format decoded by veingine::assets.
// Register a loader with caller-owned immutable settings; finalization on GL owner.
struct TextureAssetSettings {
    TextureFormat format;
    TextureFilter filter;
};
// Stable native identity tag for resident Texture payloads (not serialized).
const void *texture_asset_type_tag();
assets::AssetLoader texture_asset_loader(TextureAssetSettings *);
} // namespace veingine::graphics
