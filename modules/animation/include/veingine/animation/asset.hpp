#pragma once
#include "veingine/animation/rig.hpp"
#include "veingine/assets/loader.hpp"

namespace veingine::animation {
inline constexpr char rig_asset_kind[]="animation.rig";
// Legacy little-endian codec (unknown skeleton identity):
// u32 joint_count, u32 clip_count;
// joint_count records of u32 parent + 12 f32 inverse bind (row-major);
// clip_count records of u32 frame_count + f32 rate + frame_count*joint_count
// affine matrices (12 f32 each). Parent must precede child or be root_joint.
// V2 begins VRIG, LE u32 version=2, joint_count, clip_count, layout_bytes,
// canonical layout block, then legacy clip records (no duplicate bind data).
// No trailing bytes. AssetServer source/payload budgets still apply.
const void *rig_asset_type_tag();
assets::AssetLoader rig_asset_loader();
} // namespace veingine::animation
