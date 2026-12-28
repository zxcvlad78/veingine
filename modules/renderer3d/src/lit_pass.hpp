#pragma once
#include "veingine/renderer3d/material.hpp"
#include "alpha_pass.hpp"

namespace veingine::renderer3d::detail {
bool lit_draw_scoped(AlphaBlendState *,const LitProgram &,const Mesh3D &,const Material3D &,
                     const DirectionalLightParams &,const DirectionalShadow *,const float view[16],
                     const float model[16],float frame_mix,bool instanced,graphics::RenderError *,
                     const float camera_position[3],const SkinPalette *,double visual_seconds,
                     const PbrWind *,const LitDrawRange *,bool orthographic,const PointLightSpan *direct_points=nullptr);
} // namespace veingine::renderer3d::detail
