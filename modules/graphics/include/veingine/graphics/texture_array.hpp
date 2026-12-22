#pragma once
#include "veingine/graphics/texture.hpp"
namespace veingine::graphics {
// Owns a GL_TEXTURE_2D_ARRAY in the current owner context. Do not copy.
// Layers have identical dimensions, format and filter.
struct TextureArray {
    uint32_t id{};
    int width{}, height{}, layers{};
    TextureFormat format{TextureFormat::invalid};
};
// Requires exactly width*height*layers*channels bytes. Trilinear generates
// mipmaps independently for each layer; spatial S/T wrap is GL_REPEAT.
// Preserves array binding and unpack state.
bool texture_array_create(TextureArray *, int width, int height, int layers, TextureFormat,
                          TextureFilter, const void *bytes, size_t byte_count, RenderError *);
void texture_array_destroy(TextureArray *);
} // namespace veingine::graphics
