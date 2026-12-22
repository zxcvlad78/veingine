#pragma once
#include "veingine/graphics/types.hpp"

namespace veingine::graphics {

bool shader_link_files(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
bool shader_link_source(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
void shader_destroy(uint32_t *);

} // namespace veingine::graphics
