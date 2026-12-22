#include "veingine/graphics/asset.hpp"
#include "veingine/assets/texture.hpp"
#include <limits.h>
#include <string.h>
namespace veingine::graphics {
namespace {
uint8_t texture_tag, texture_array_tag;

template <typename T> struct DecodedTexture {
    const T *data;
    float cutoff;
};
bool cutoff(const TextureAssetSettings *settings, uint64_t variant, float *out) {
    if (!settings || !texture_storage_channels(settings->format) ||
        (settings->filter != TextureFilter::nearest && settings->filter != TextureFilter::linear &&
         settings->filter != TextureFilter::trilinear))
        return false;
    float value = settings->alpha_cutoff;
    if (settings->alpha_cutoff_from_variant) {
        if (value != 0 || variant > UINT32_MAX)
            return false;
        const uint32_t bits = static_cast<uint32_t>(variant);
        static_assert(sizeof(value) == sizeof(bits));
        memcpy(&value, &bits, sizeof(value));
        if (value == 0 && bits != 0) // require one canonical zero cache key
            return false;
    }
    if (!(value >= 0 && value <= 1) || (value > 0 && settings->filter != TextureFilter::trilinear))
        return false;
    *out = value;
    return true;
}
template <typename T>
assets::AssetError decoded_texture(assets::AssetArena *arena, const T *data, float value, void **out) {
    auto *stage = static_cast<DecodedTexture<T> *>(
        assets::asset_allocate(arena, sizeof(DecodedTexture<T>), alignof(DecodedTexture<T>)));
    if (!stage)
        return {assets::asset_allocation_status(arena), 0};
    *stage = {data, value};
    *out = stage;
    return {assets::ASSET_OK, 0};
}
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *opaque, void **out) {
    const auto *settings = static_cast<const TextureAssetSettings *>(opaque);
    float value = 0;
    if (!cutoff(settings, in.variant, &value))
        return {assets::ASSET_DECODE, 0};
    assets::TextureData *data{};
    const auto result =
        assets::texture_decode_native(in, arena, texture_storage_channels(settings->format), &data);
    return result.status == assets::ASSET_OK ? decoded_texture(arena, data, value, out) : result;
}
assets::AssetError finalize(const void *decoded, assets::AssetArena *arena, void *opaque, void **out) {
    if (!decoded || !opaque)
        return {assets::ASSET_FINALIZE, 0};
    const auto &stage = *static_cast<const DecodedTexture<assets::TextureData> *>(decoded);
    const auto &d = *stage.data;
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
                        d.pixels, &error, stage.cutoff))
        return {assets::ASSET_FINALIZE, 0};
    return {assets::ASSET_OK, 0};
}
void destroy(void *p, void *) { texture_destroy(static_cast<Texture *>(p)); }
assets::AssetError decode_array(const assets::AssetInput &in, assets::AssetArena *arena,
                                void *opaque, void **out) {
    const auto *settings = static_cast<const TextureAssetSettings *>(opaque);
    float value = 0;
    if (!cutoff(settings, in.variant, &value))
        return {assets::ASSET_DECODE, 0};
    assets::TextureArrayData *data{};
    const auto result =
        assets::texture_array_decode_native(in, arena, texture_storage_channels(settings->format), &data);
    return result.status == assets::ASSET_OK ? decoded_texture(arena, data, value, out) : result;
}
assets::AssetError finalize_array(const void *decoded, assets::AssetArena *arena, void *opaque, void **out) {
    if (!decoded || !opaque)
        return {assets::ASSET_FINALIZE, 0};
    const auto &stage = *static_cast<const DecodedTexture<assets::TextureArrayData> *>(decoded);
    const auto &d = *stage.data;
    const auto &settings = *static_cast<const TextureAssetSettings *>(opaque);
    const auto channels = texture_storage_channels(settings.format);
    if (!channels || d.channels != channels || d.width > INT_MAX || d.height > INT_MAX || d.layers > INT_MAX)
        return {assets::ASSET_FINALIZE, 0};
    auto *t = static_cast<TextureArray *>(assets::asset_allocate(arena, sizeof(TextureArray), alignof(TextureArray)));
    if (!t)
        return {assets::asset_allocation_status(arena), 0};
    *t = {};
    *out = t;
    RenderError error{};
    if (!texture_array_create(t, int(d.width), int(d.height), int(d.layers), settings.format, settings.filter,
                              d.pixels, d.byte_count, &error, stage.cutoff))
        return {assets::ASSET_FINALIZE, 0};
    return {assets::ASSET_OK, 0};
}
void destroy_array(void *p, void *) { texture_array_destroy(static_cast<TextureArray *>(p)); }
} // namespace
uint64_t texture_alpha_cutoff_variant(float value) {
    if (value == 0)
        return 0;
    uint32_t bits{};
    static_assert(sizeof(value) == sizeof(bits));
    memcpy(&bits, &value, sizeof(value));
    return bits;
}
const void *texture_asset_type_tag() { return &texture_tag; }
assets::AssetLoader texture_asset_loader(TextureAssetSettings *settings) {
    return {decode, finalize, destroy, settings, texture_asset_type_tag()};
}
const void *texture_array_asset_type_tag() { return &texture_array_tag; }
assets::AssetLoader texture_array_asset_loader(TextureAssetSettings *settings) {
    return {decode_array, finalize_array, destroy_array, settings, texture_array_asset_type_tag()};
}
} // namespace veingine::graphics
