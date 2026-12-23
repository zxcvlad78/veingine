#pragma once
#include "veingine/graphics/types.hpp"

namespace veingine::graphics {

// mask8 stores one coverage byte and samples as (1,1,1,coverage).
// rgba8 stores linear RGBA. srgb8_alpha8 stores sRGB RGB and linear alpha;
// sampled RGB is decoded by the GPU before filtering, never on the CPU.
enum class TextureFormat { mask8, rgba8, srgb8_alpha8, invalid };
constexpr unsigned texture_storage_channels(TextureFormat format) {
    switch (format) {
    case TextureFormat::mask8: return 1;
    case TextureFormat::rgba8:
    case TextureFormat::srgb8_alpha8: return 4;
    default: return 0;
    }
}
enum class TextureFilter { nearest, linear, trilinear };
// Trilinear generates a complete mip chain for initialized CPU image data.
// Render targets and allocation without initial data do not support it.
// Owns a GL texture in the current context. Do not copy owning handles.
struct Texture {
    uint32_t id{};
    int width{}, height{};
    TextureFormat format{TextureFormat::invalid};
};
// Requires a current owner context. Input must point to at least width*height
// tightly packed bytes (R8) or 4*width*height bytes (RGBA8/sRGB8-alpha8), or null to allocate
// with nearest/linear only. Trilinear generates GPU mipmaps from the uploaded pixels.
// A positive alpha_cutoff (trilinear only) preserves approximate texel coverage
// at that cutoff on lower mip levels. RGB and level zero are unchanged, and
// fully opaque/transparent texels in generated levels stay so. Binary cutoff
// ties/coarse mip resolution and bilinear/trilinear sampling prevent exact
// screen coverage guarantees; do not use for ordinary blended transparency.
// Preserves the current unit's texture binding and pack/unpack state. Pending caller GL
// errors fail the operation before state changes, with a separate diagnostic.
bool texture_create(Texture *, int width, int height, TextureFormat, TextureFilter, const void *bytes,
                    RenderError *, float alpha_cutoff = 0);
// Replace the entire base image of a nearest/linear texture; rejects mipmapped
// textures. Byte extent and caller GL pixel/binding state are validated.
bool texture_update(const Texture &, const void *bytes, size_t byte_count, RenderError *);
void texture_destroy(Texture *);

} // namespace veingine::graphics
