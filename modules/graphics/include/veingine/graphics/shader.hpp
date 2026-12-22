#pragma once
#include "veingine/graphics/types.hpp"

namespace veingine::graphics {

// Owner GL context, output must be zero; each file is bounded, nonempty regular NUL-free GLSL source.
// Caller owns linked program and must destroy it before context teardown.
bool shader_link_files(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
bool shader_link_source(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
void shader_destroy(uint32_t *);

} // namespace veingine::graphics
