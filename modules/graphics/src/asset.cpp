#include "veingine/graphics/asset.hpp"
#include "veingine/assets/binary.hpp"
#include <limits.h>
#include <string.h>
namespace veingine::graphics {
namespace {
uint8_t texture_tag;
struct Decoded {
    int width, height;
    const void *pixels;
};
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *opaque, void **out) {
    const auto *settings = static_cast<const TextureAssetSettings *>(opaque);
    if (!settings || in.size < 8 || !in.bytes ||
        (settings->format != TextureFormat::mask8 && settings->format != TextureFormat::rgba8) ||
        (settings->filter != TextureFilter::nearest && settings->filter != TextureFilter::linear))
        return {assets::ASSET_DECODE, 0};
    uint32_t w = assets::read_u32_le(in.bytes), h = assets::read_u32_le(in.bytes + 4);
    size_t channels = settings->format == TextureFormat::mask8 ? 1 : 4;
    if (!w || !h || w > INT_MAX || h > INT_MAX || size_t(w) > SIZE_MAX / h ||
        size_t(w) * h > SIZE_MAX / channels || size_t(w) * h * channels != in.size - 8)
        return {assets::ASSET_DECODE, 0};
    auto *d = static_cast<Decoded *>(assets::asset_allocate(arena, sizeof(Decoded), alignof(Decoded)));
    if (!d)
        return {assets::asset_allocation_status(arena), 0};
    auto *pixels = assets::asset_allocate(arena, in.size - 8, alignof(uint8_t));
    if (!pixels)
        return {assets::asset_allocation_status(arena), 0};
    memcpy(pixels, in.bytes + 8, in.size - 8);
    *d = {int(w), int(h), pixels};
    *out = d;
    return {assets::ASSET_OK, 0};
}
assets::AssetError finalize(const void *decoded, assets::AssetArena *arena, void *opaque, void **out) {
    const auto &d = *static_cast<const Decoded *>(decoded);
    const auto &settings = *static_cast<const TextureAssetSettings *>(opaque);
    auto *t = static_cast<Texture *>(assets::asset_allocate(arena, sizeof(Texture), alignof(Texture)));
    if (!t)
        return {assets::asset_allocation_status(arena), 0};
    *t = {};
    *out = t;
    RenderError error{};
    if (!texture_create(t, d.width, d.height, settings.format, settings.filter, d.pixels, &error))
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
