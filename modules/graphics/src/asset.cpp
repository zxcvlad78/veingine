#include "veingine/graphics/asset.hpp"
#include "veingine/assets/texture.hpp"
#include <limits.h>
namespace veingine::graphics {
namespace {
uint8_t texture_tag;
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *opaque, void **out) {
    const auto *settings = static_cast<const TextureAssetSettings *>(opaque);
    if (!settings || !texture_storage_channels(settings->format) ||
        (settings->filter != TextureFilter::nearest && settings->filter != TextureFilter::linear &&
         settings->filter != TextureFilter::trilinear))
        return {assets::ASSET_DECODE, 0};
    assets::TextureData *data{};
    const auto result =
        assets::texture_decode_native(in, arena, texture_storage_channels(settings->format), &data);
    if (result.status == assets::ASSET_OK)
        *out = data;
    return result;
}
assets::AssetError finalize(const void *decoded, assets::AssetArena *arena, void *opaque, void **out) {
    if (!decoded || !opaque)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const assets::TextureData *>(decoded);
    const auto &settings = *static_cast<const TextureAssetSettings *>(opaque);
    const auto channels = texture_storage_channels(settings.format);
    if (!channels || d.channels != channels || d.width > INT_MAX || d.height > INT_MAX)
        return {assets::ASSET_FINALIZE, 0};
    auto *t = static_cast<Texture *>(assets::asset_allocate(arena, sizeof(Texture), alignof(Texture)));
    if (!t)
        return {assets::asset_allocation_status(arena), 0};
    *t = {};
    *out = t;
    RenderError error{};
    if (!texture_create(t, static_cast<int>(d.width), static_cast<int>(d.height), settings.format, settings.filter,
                        d.pixels, &error))
        return {assets::ASSET_FINALIZE, 0};
    return {assets::ASSET_OK, 0};
}
void destroy(void *p, void *) { texture_destroy(static_cast<Texture *>(p)); }
} // namespace
const void *texture_asset_type_tag() { return &texture_tag; }
assets::AssetLoader texture_asset_loader(TextureAssetSettings *settings) {
    return {decode, finalize, destroy, settings, texture_asset_type_tag()};
}
} // namespace veingine::graphics
