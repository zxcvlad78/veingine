#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {
// Portable schema affinity for a single 2D image; independent of GPU format.
inline constexpr char texture_asset_kind[]="texture";
// Backend-independent native image data. Pixels are tightly packed rows,
// either one byte of coverage or four bytes RGBA per pixel.
struct TextureData {
    uint32_t width, height, channels;
    const uint8_t *pixels;
};
// Native format: LE u32 width, height, then exactly width*height*channels
// bytes. Channels (1 or 4) are supplied by the registered asset type.
// Copy into a single arena allocation; output only changes on success.
AssetError texture_decode_native(const AssetInput &, AssetArena *, uint32_t channels, TextureData **out);
// Texture arrays have the same dimensions and channel layout on every layer.
struct TextureArrayData {
    uint32_t width, height, layers, channels;
    const uint8_t *pixels;
    size_t byte_count;
};
// Native format: LE u32 width, height, layer count, then packed layer pixels.
// Zero means invalid or overflowing dimensions/channels.
size_t texture_array_pixel_size(uint32_t width, uint32_t height, uint32_t layers, uint32_t channels);
size_t texture_array_native_size(uint32_t width, uint32_t height, uint32_t layers, uint32_t channels);
// Supports in-place export: source pixels/descriptor may overlap output.
bool texture_array_encode_native(const TextureArrayData &, void *out, size_t capacity);
AssetError texture_array_decode_native(const AssetInput &, AssetArena *, uint32_t channels,
                                       TextureArrayData **out);
} // namespace veingine::assets
