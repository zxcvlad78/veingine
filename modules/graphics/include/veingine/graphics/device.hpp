#pragma once
#include "veingine/graphics/types.hpp"

namespace veingine::graphics {

// Requires current owning GL context and no pending GL errors.
// Reads tightly packed RGBA8 from caller-selected read framebuffer, preserving pack state.
bool read_rgba(Viewport, void *pixels, size_t capacity, RenderError *);
const char *render_device_name();
void render_finish();

} // namespace veingine::graphics
