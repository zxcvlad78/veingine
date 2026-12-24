#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/assets/skeleton_layout.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/graphics/types.hpp"

namespace veingine::renderer3d {
struct SkinClip {
    uint32_t first_frame, frame_count;
    float sample_rate{}; // actual native VRIG clip timing, retained without CPU matrices
};
// Immutable GPU buffer texture of baked row-major affine matrices:
// frame-major, joint-minor, three RGBA32F texels per joint.
struct SkinPalette {
    uint32_t texture{}, buffer{}, joint_count{}, frame_count{}, clip_count{};
    const SkinClip *clips{};
    assets::SkeletonLayoutId skeleton{};
};
const void *skin_palette_asset_type_tag();
assets::AssetLoader skin_palette_asset_loader();
// The palette is borrowed from the resource server until its next mutation.
const SkinPalette *skin_palette_asset(const assets::AssetServer *, assets::AssetHandle);
bool skin_palette_frame(const SkinPalette &, uint32_t clip, uint32_t local_frame, uint32_t *absolute);
bool skin_palette_offsets(const SkinPalette &, uint32_t joint_count, uint32_t first, uint32_t second,
                          float fraction, uint32_t *texel_a, uint32_t *texel_b);
} // namespace veingine::renderer3d
