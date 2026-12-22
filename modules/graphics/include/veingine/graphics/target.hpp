#pragma once
#include "veingine/graphics/texture.hpp"

namespace veingine::graphics {

// Owns a framebuffer and its attachments. Do not copy or separately delete attachments.
struct RenderTarget {
    uint32_t framebuffer{}, color{}, depth{};
    int width{}, height{};
};
// Requires a current owning GL context; preserves read/draw framebuffer,
// texture and pixel-store bindings, success or failure.
bool target_create(RenderTarget *, int width, int height, bool color, bool depth, TextureFilter,
                   RenderError *);
void target_destroy(RenderTarget *);
// Null binds the default framebuffer; caller sets its viewport.
void target_bind(const RenderTarget *);

} // namespace veingine::graphics
