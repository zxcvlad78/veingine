#pragma once
#include "veingine/graphics/types.hpp"

namespace veingine::graphics {

// mask8 stores one byte per texel and samples as (1,1,1,coverage).
enum class TextureFormat { mask8, rgba8 };
enum class TextureFilter { nearest, linear };
// Owns a GL texture in the current context. Do not copy owning handles.
struct Texture {
    uint32_t id{};
    int width{}, height{};
};
// Requires a current owner context. Input must point to at least width*height
// tightly packed bytes (R8) or 4*width*height bytes (RGBA8), or null to allocate.
// Preserves the current unit's texture binding and unpack state. Pending caller GL
// errors fail the operation before state changes, with a separate diagnostic.
bool texture_create(Texture *, int width, int height, TextureFormat, TextureFilter, const void *bytes,
                    RenderError *);
void texture_destroy(Texture *);

} // namespace veingine::graphics
