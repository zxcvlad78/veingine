#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/assets/skeleton_layout.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/graphics/types.hpp"
#include "veingine/renderer3d/mesh.hpp"
#include "veingine/animation/player.hpp"

namespace veingine::renderer3d {
struct SkinRenderer;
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
    uint64_t source_size{};
    uint32_t source_crc32c{};
};
const void *skin_palette_asset_type_tag();
assets::AssetLoader skin_palette_asset_loader();
// The palette is borrowed from the resource server until its next mutation.
const SkinPalette *skin_palette_asset(const assets::AssetServer *, assets::AssetHandle);
// Native rig/palette derived from the same source fingerprint and known layout.
// Fingerprint detects accidental revision mismatch, not malicious tampering.
bool skin_palette_matches_rig(const SkinPalette &,const animation::RigData &);
// CPU sampling and GPU projection share the same exact ready rig lookup.
// The palette type can be fixed by its native owner, or resolved by tag.
// Independent pass state, no allocation or per-entity cache.
struct SkinReadPass {
    animation::RigReadPass rig{};
    assets::ReadyReadPass<SkinPalette> palette{};
};
bool skin_read_begin(SkinReadPass *,const assets::AssetServer *,assets::AssetTypeId rig_type,
    assets::AssetTypeId palette_type={});
bool skin_read_sample(SkinReadPass *,const animation::AnimationPlayer &,assets::AssetHandle palette,
    assets::SkeletonLayoutId expected,SkinRenderer *);
// Resolve a current sampled CPU player to actual absolute GPU frame indices.
// Does not mutate out on failure; caller must retain both native resources.
bool skin_renderer_sample(const assets::AssetServer *,assets::AssetTypeId rig_type,
    const animation::AnimationPlayer &,assets::AssetHandle palette,assets::SkeletonLayoutId expected,SkinRenderer *);
bool skin_palette_frame(const SkinPalette &, uint32_t clip, uint32_t local_frame, uint32_t *absolute);
bool skin_palette_offsets(const SkinPalette &, uint32_t joint_count, uint32_t first, uint32_t second,
                          float fraction, uint32_t *texel_a, uint32_t *texel_b);
// Build immutable bind-space per-joint bounds into caller-provided storage.
// Uses the same validated vertex/weight semantics as the native mesh upload.
bool skin_influence_bounds(const assets::SkinnedMeshVertex *,size_t count,uint32_t joints,
                           SkinInfluenceBounds *out,float *weight_min,float *weight_max);
// Conservative local posed bounds from the actual two GPU-palette frames.
// Convex influence bounds and measured non-unit weight sums are accounted
// for; no per-vertex CPU duplication, GPU readback, or frame allocation.
bool skin_pose_bounds(const Mesh3D &,const animation::PaletteView &,Bounds3D *);
} // namespace veingine::renderer3d
