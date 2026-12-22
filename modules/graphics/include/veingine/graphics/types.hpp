#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::graphics {

struct RenderError {
    char message[512];
};
enum class BufferUsage { immutable, stream };
struct Viewport {
    int x, y, width, height;
};

} // namespace veingine::graphics
