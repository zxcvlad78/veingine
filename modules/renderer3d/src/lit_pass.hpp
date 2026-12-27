#pragma once
#include "veingine/renderer3d/material.hpp"
#include <GL/glew.h>

namespace veingine::renderer3d::detail {
// Lazily captures the caller state for one contiguous blended run. Only the
// lit draw may begin the state, after its validation; owner restores on every
// exit. Direct lit_draw uses the same state locally.
enum class AlphaBlendApi : uint8_t {shared,core,arb};
struct AlphaBlendState {
    GLint src_rgb{},dst_rgb{},src_a{},dst_a{},eq_rgb{},eq_a{};
    GLboolean blend{},depth{},write{};
    bool active{};
    AlphaBlendApi api{};
};
bool alpha_blend_end(AlphaBlendState &,graphics::RenderError *);
bool lit_draw_scoped(AlphaBlendState *,const LitProgram &,const Mesh3D &,const Material3D &,
                     const DirectionalLightParams &,const DirectionalShadow *,const float view[16],
                     const float model[16],float frame_mix,bool instanced,graphics::RenderError *,
                     const float camera_position[3],const SkinPalette *,double visual_seconds,
                     const PbrWind *,const LitDrawRange *,bool orthographic);
} // namespace veingine::renderer3d::detail
