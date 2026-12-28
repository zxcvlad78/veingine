#pragma once
#include "veingine/graphics/types.hpp"
#include "veingine/assets/types.hpp"

namespace veingine::assets { struct AssetServer; }

namespace veingine::graphics {

// Owner GL context, output must be zero; each compatibility file is a
// bounded (one MiB), nonempty regular NUL-free GLSL source. Assets owns IO.
// Prefer the typed AssetServer path below for application resources.
// Caller owns linked program and must destroy it before context teardown.
bool shader_link_files(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
bool shader_link_source(const char *vertex, const char *fragment, uint32_t *program, RenderError *);
void shader_destroy(uint32_t *);

// Owned GL program and the exact source revisions which produced it.
// Initialize to {}; do not copy; destroy in the owning context. The caller
// retains both dependency handles. No borrowed source memory is stored.
struct ShaderAssetProgram {
    uint32_t program{};
    assets::AssetHandle vertex{}, fragment{};
    uint64_t vertex_revision{}, fragment_revision{};
};
// Called in the owning GL context, on AssetServer owner or immutable read
// phase (no concurrent pump/reload/release). Enqueue all intended stage
// reloads before this call. Both typed shader source assets must be settled,
// ready and have a successful last load. A new complete
// executable replaces the old one only after successful compile/link.
// Unchanged successful pairs are a no-op; on false, all state stays unchanged.
// A successfully replaced currently bound program may remain bound per GL
// deletion semantics; caller binds the new program before drawing.
bool shader_asset_program_update(const assets::AssetServer *, assets::AssetHandle vertex,
                                 assets::AssetHandle fragment, ShaderAssetProgram *, RenderError *);
void shader_asset_program_destroy(ShaderAssetProgram *);

} // namespace veingine::graphics
