#pragma once
#include "veingine/graphics/texture.hpp"

namespace veingine::graphics {

struct RenderTarget {
    uint32_t framebuffer{}, color{}, depth{};
    int width{}, height{};
};
bool target_create(RenderTarget *, int width, int height, bool color, bool depth, TextureFilter,
                   RenderError *);
void target_destroy(RenderTarget *);
void target_bind(const RenderTarget *);

} // namespace veingine::graphics
