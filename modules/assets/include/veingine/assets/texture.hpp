#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {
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
} // namespace veingine::assets
