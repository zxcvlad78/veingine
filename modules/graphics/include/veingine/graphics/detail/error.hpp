#pragma once
#include "veingine/graphics/types.hpp"
#include <stdio.h>
namespace veingine::graphics::detail {
inline bool render_fail(RenderError *error, const char *reason) {
    if (error)
        snprintf(error->message, sizeof(error->message), "%s", reason);
    return false;
}
} // namespace veingine::graphics::detail
