#pragma once
#include "veingine/animation/rig.hpp"
#include "veingine/assets/loader.hpp"

namespace veingine::animation {
// Native little-endian codec:
// u32 joint_count, u32 clip_count;
// joint_count records of u32 parent + 12 f32 inverse bind (row-major);
// clip_count records of u32 frame_count + f32 rate + frame_count*joint_count
// affine matrices (12 f32 each). Parent must precede child or be root_joint.
// No trailing bytes. Limits supplied by AssetServer source/payload budgets.
const void *rig_asset_type_tag();
assets::AssetLoader rig_asset_loader();
} // namespace veingine::animation
