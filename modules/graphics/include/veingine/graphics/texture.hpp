#pragma once
#include "veingine/graphics/types.hpp"

namespace veingine::graphics {

enum class TextureFormat { mask8, rgba8 };
enum class TextureFilter { nearest, linear };
struct Texture {
    uint32_t id{};
    int width{}, height{};
};
bool texture_create(Texture *, int width, int height, TextureFormat, TextureFilter, const void *bytes,
                    RenderError *);
void texture_destroy(Texture *);

} // namespace veingine::graphics
