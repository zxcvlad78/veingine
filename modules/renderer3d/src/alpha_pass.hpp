#pragma once
#include "veingine/graphics/types.hpp"
#include <GL/glew.h>

namespace veingine::renderer3d::detail {
// Lazily captures buffer-zero blending and common depth state for one
// contiguous source-over draw scope. Begin after validation; owner restores
// on every exit. RGB is source-over; alpha factors are explicit per pass.
enum class AlphaBlendApi : uint8_t {shared,core,arb};
struct AlphaBlendState {
    GLint src_rgb{},dst_rgb{},src_a{},dst_a{},eq_rgb{},eq_a{};
    GLboolean blend{},depth{},write{};
    bool active{};
    AlphaBlendApi api{};
};
void alpha_blend_begin(AlphaBlendState &,GLenum source_alpha,GLenum destination_alpha);
bool alpha_blend_end(AlphaBlendState &,graphics::RenderError *);
} // namespace veingine::renderer3d::detail
