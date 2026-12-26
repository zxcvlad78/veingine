#pragma once
#include "veingine/assets/skeleton_layout.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::animation {

// Row-major affine matrix [3 rows of 4 floats], in mesh-local space.
// Baked skinning palette = animated global joint transform * inverse bind.
struct AffineMatrix { float values[12]; };
constexpr uint32_t root_joint = UINT32_MAX;
struct Joint { uint32_t parent; AffineMatrix inverse_bind; };
struct Clip {
    uint32_t frame_count;
    float sample_rate; // samples/second
    // Frame-major, joint-minor; same joint ordering as the rig.
    const AffineMatrix *frames;
};
struct RigData {
    uint32_t joint_count, clip_count;
    const Joint *joints;
    const Clip *clips;
    assets::SkeletonLayoutId layout{};
    // Diagnostic content identity for independently decoded CPU/GPU assets.
    // Not authentication or an identifier serialized to ECSDB.
    uint64_t source_size{};
    uint32_t source_crc32c{};
};
struct Sample { uint32_t frame0, frame1; float fraction; };
struct PaletteView {
    const AffineMatrix *first, *second;
    uint32_t joint_count;
    float fraction;
};
// Samples uniformly baked clips. Looping period = frame_count/sample_rate;
// last frame blends to first. Nonlooping endpoint = (frame_count-1)/sample_rate.
// Negative time wraps on loops, clamps to zero otherwise. Invalid input fails.
bool clip_sample(const Clip &, double time_seconds, bool loop, Sample *);
bool clip_advance(const Clip &, double time_seconds, double delta_seconds, bool loop,
                  double *normalized_time, Sample *);
bool rig_palette(const RigData &, uint32_t clip, const Sample &, PaletteView *);
// Same flattened clip order as the GPU palette; supports a transition across
// clips without storing a second matrix array.
bool rig_palette_absolute(const RigData &,uint32_t first,uint32_t second,float fraction,PaletteView *);

} // namespace veingine::animation
