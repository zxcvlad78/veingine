#pragma once
#include "veingine/graphics/types.hpp"

namespace veingine::graphics {

bool read_rgba(Viewport, void *pixels, size_t capacity, RenderError *);
const char *render_device_name();
void render_finish();

} // namespace veingine::graphics
