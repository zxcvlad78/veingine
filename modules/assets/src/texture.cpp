#include "veingine/assets/texture.hpp"
#include "internal.hpp"
#include "veingine/assets/binary.hpp"
#include <string.h>

namespace veingine::assets {
AssetError texture_decode_native(const AssetInput &in, AssetArena *arena, uint32_t channels,
                                 TextureData **out) {
    constexpr size_t header_size = 2 * sizeof(uint32_t);
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    if (!in.bytes || in.size < header_size || (channels != 1 && channels != 4))
        return {ASSET_DECODE, 0};
    const uint32_t width = read_u32_le(in.bytes), height = read_u32_le(in.bytes + sizeof(uint32_t));
    if (!width || !height || size_t(width) > SIZE_MAX / height ||
        size_t(width) * height > SIZE_MAX / channels)
        return {ASSET_DECODE, 0};
    const size_t bytes = size_t(width) * height * channels;
    if (bytes != in.size - header_size || bytes > SIZE_MAX - sizeof(TextureData))
        return {ASSET_DECODE, 0};
    // Original input is borrowed by the decoder. Keep one arena allocation
    // containing both the descriptor and its independently owned pixel data.
    auto *data =
        static_cast<TextureData *>(asset_allocate(arena, sizeof(TextureData) + bytes, alignof(TextureData)));
    if (!data)
        return {asset_allocation_status(arena), 0};
    auto *pixels = reinterpret_cast<uint8_t *>(data + 1);
    memcpy(pixels, in.bytes + header_size, bytes);
    *data = {width, height, channels, pixels};
    *out = data;
    return {ASSET_OK, 0};
}
} // namespace veingine::assets
