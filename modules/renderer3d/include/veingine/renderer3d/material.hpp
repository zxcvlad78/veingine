#pragma once
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/renderer3d/mesh.hpp"

namespace veingine::renderer3d {
// Minimal linear-space directional material. Lights/material coefficients belong
// to the client. A custom shader can use the same mesh input layout directly.
struct LitProgram {
    uint32_t id{};
    int view{}, model{}, frame_mix{}, instanced{}, texture{}, textured{}, tint{};
    int light_direction{}, light_color{}, ambient{}, shadow_map{}, has_shadow{}, light_matrix{},
        shadow_bias{};
};
struct Material3D {
    const graphics::Texture *albedo;
    float tint[4];
};
struct DirectionalLightParams {
    float direction[3]; // from surface towards light
    float color[3];
    float ambient[3];
};
struct DirectionalShadow {
    const graphics::RenderTarget *target; // completed depth-only render
    float view_projection[16];
    float bias;
};
bool lit_program_create(LitProgram *, graphics::RenderError *);
void lit_program_destroy(LitProgram *);
// The caller owns render target/state, mesh, textures, and program.
// view_projection and model are column-major. Non-instanced model is nonsingular affine.
// For instanced lit rendering every uploaded instance must be nonsingular affine;
// caller validates nonsingularity before upload (the CPU instance payload is not retained).
bool lit_draw(const LitProgram &, const Mesh3D &, const Material3D &, const DirectionalLightParams &,
              const DirectionalShadow *, const float view_projection[16], const float model[16],
              float frame_mix, bool instanced, graphics::RenderError *);
} // namespace veingine::renderer3d
