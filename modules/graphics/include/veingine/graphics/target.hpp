#pragma once
#include "veingine/graphics/texture.hpp"

namespace veingine::graphics {

// Render attachments are linear; rgba16f preserves HDR values beyond [0,1].
// The source texture encoding API is separate: these formats are GPU storage only.
enum class TargetColorFormat { none, rgba8, rgba16f };
// Owns a framebuffer and its attachments. Do not copy or separately delete attachments.
struct RenderTarget {
    uint32_t framebuffer{}, color{}, depth{};
    int width{}, height{};
    TargetColorFormat color_format{TargetColorFormat::none};
};
// Requires a current owning GL context; preserves read/draw framebuffer,
// texture and pixel-store bindings, success or failure. Only nearest/linear filters.
bool target_create(RenderTarget *, int width, int height, TargetColorFormat color, bool depth,
                   TextureFilter, RenderError *);
// Legacy linear RGBA8 color (true), or depth-only (false).
bool target_create(RenderTarget *, int width, int height, bool color, bool depth, TextureFilter,
                   RenderError *);
void target_destroy(RenderTarget *);
// Null binds the default framebuffer; caller sets its viewport.
void target_bind(const RenderTarget *);

} // namespace veingine::graphics
