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
static constexpr size_t array_header_size = 3 * sizeof(uint32_t);
size_t texture_array_pixel_size(uint32_t width, uint32_t height, uint32_t layers, uint32_t channels) {
    if (!width || !height || !layers || (channels != 1 && channels != 4) ||
        size_t(width) > SIZE_MAX / height)
        return 0;
    const size_t area = size_t(width) * height;
    if (area > SIZE_MAX / layers || area * layers > SIZE_MAX / channels)
        return 0;
    return area * layers * channels;
}
size_t texture_array_native_size(uint32_t width, uint32_t height, uint32_t layers, uint32_t channels) {
    const size_t bytes = texture_array_pixel_size(width, height, layers, channels);
    return bytes && bytes <= SIZE_MAX - array_header_size ? bytes + array_header_size : 0;
}
bool texture_array_encode_native(const TextureArrayData &source, void *out, size_t capacity) {
    // Snapshot the descriptor before writing: an in-place export may overlap
    // either its pixel bytes or the descriptor itself.
    const TextureArrayData d = source;
    const size_t size = texture_array_native_size(d.width, d.height, d.layers, d.channels);
    if (!size || !out || capacity < size || !d.pixels || d.byte_count != size - array_header_size)
        return false;
    auto *p = static_cast<uint8_t *>(out);
    memmove(p + array_header_size, d.pixels, d.byte_count);
    write_u32_le(p, d.width);
    write_u32_le(p + sizeof(uint32_t), d.height);
    write_u32_le(p + 2 * sizeof(uint32_t), d.layers);
    return true;
}
AssetError texture_array_decode_native(const AssetInput &in, AssetArena *arena, uint32_t channels,
                                       TextureArrayData **out) {
    if (!arena || !arena->server || !out)
        return {ASSET_INVALID, 0};
    if (!in.bytes || in.size < array_header_size)
        return {ASSET_DECODE, 0};
    const uint32_t width = read_u32_le(in.bytes), height = read_u32_le(in.bytes + sizeof(uint32_t)),
                   layers = read_u32_le(in.bytes + 2 * sizeof(uint32_t));
    const size_t size = texture_array_native_size(width, height, layers, channels);
    if (!size || size != in.size || size - array_header_size > SIZE_MAX - sizeof(TextureArrayData))
        return {ASSET_DECODE, 0};
    const size_t bytes = size - array_header_size;
    auto *data = static_cast<TextureArrayData *>(
        asset_allocate(arena, sizeof(TextureArrayData) + bytes, alignof(TextureArrayData)));
    if (!data)
        return {asset_allocation_status(arena), 0};
    auto *pixels = reinterpret_cast<uint8_t *>(data + 1);
    memcpy(pixels, in.bytes + array_header_size, bytes);
    *data = {width, height, layers, channels, pixels, bytes};
    *out = data;
    return {ASSET_OK, 0};
}
} // namespace veingine::assets
