#include "veingine/animation/rig.hpp"
#include <math.h>

namespace veingine::animation {
static bool normalize(const Clip &clip, double time, bool loop, double *out) {
    if (!clip.frame_count || !isfinite(clip.sample_rate) || clip.sample_rate <= 0 || !isfinite(time))
        return false;
    const double duration = double(loop ? clip.frame_count : clip.frame_count - 1) / clip.sample_rate;
    if (loop) {
        time = fmod(time, duration);
        if (time < 0) time += duration;
        // Floating-point rounding can turn a tiny negative residue into duration.
        if (time >= duration) time = 0;
    } else {
        if (time < 0) time = 0;
        if (time > duration) time = duration;
    }
    *out = time;
    return true;
}
static Sample normalized_sample(const Clip &clip, double time, bool loop) {
    if (clip.frame_count == 1) return {};
    if (!loop && time >= double(clip.frame_count - 1) / clip.sample_rate)
        return {clip.frame_count - 1, clip.frame_count - 1, 0};
    const double frame = time * clip.sample_rate;
    if (frame >= double(clip.frame_count))
        return loop ? Sample{} : Sample{clip.frame_count - 1, clip.frame_count - 1, 0};
    const uint32_t first = static_cast<uint32_t>(frame);
    if (first == clip.frame_count - 1 && !loop)
        return {first, first, 0};
    return {first, first + 1 == clip.frame_count ? 0 : first + 1,
            static_cast<float>(frame - first)};
}
bool clip_sample(const Clip &clip, double time, bool loop, Sample *out) {
    double normalized{};
    if (!out || !normalize(clip, time, loop, &normalized))
        return false;
    *out = normalized_sample(clip, normalized, loop);
    return true;
}
bool clip_advance(const Clip &clip, double time, double delta, bool loop,
                  double *out_time, Sample *out) {
    double normalized{};
    if (!out_time || !out || !isfinite(delta) || !normalize(clip, time, loop, &normalized))
        return false;
    if (loop) {
        // Reduce huge deltas before addition, preventing overflow and loss of
        // the accumulated phase. Both operands now fit within two periods.
        const double duration = double(clip.frame_count) / clip.sample_rate;
        delta = fmod(delta, duration);
    }
    if (!normalize(clip, normalized + delta, loop, &normalized))
        return false;
    *out_time = normalized;
    *out = normalized_sample(clip, normalized, loop);
    return true;
}
bool rig_palette(const RigData &rig, uint32_t clip_index, const Sample &sample, PaletteView *out) {
    if (!out || !rig.joint_count || !rig.clips || clip_index >= rig.clip_count ||
        !isfinite(sample.fraction) || sample.fraction < 0 || sample.fraction > 1)
        return false;
    const auto &clip = rig.clips[clip_index];
    if (!clip.frames || sample.frame0 >= clip.frame_count || sample.frame1 >= clip.frame_count ||
        size_t(clip.frame_count) > SIZE_MAX / sizeof(AffineMatrix) / rig.joint_count)
        return false;
    *out = {clip.frames + size_t(sample.frame0) * rig.joint_count,
            clip.frames + size_t(sample.frame1) * rig.joint_count, rig.joint_count, sample.fraction};
    return true;
}
bool rig_palette_absolute(const RigData &rig,uint32_t first,uint32_t second,float fraction,PaletteView *out){
    if(!out||!rig.joint_count||!rig.clips||!isfinite(fraction)||fraction<0||fraction>1)return false;
    const AffineMatrix *a=nullptr,*b=nullptr;uint64_t offset=0;
    for(uint32_t i=0;i<rig.clip_count&&(!a||!b);++i){
        const auto &clip=rig.clips[i];
        if(!clip.frame_count||!clip.frames||size_t(clip.frame_count)>SIZE_MAX/sizeof(AffineMatrix)/rig.joint_count)return false;
        const uint64_t end=offset+clip.frame_count;
        if(first>=offset&&first<end)a=clip.frames+size_t(first-offset)*rig.joint_count;
        if(second>=offset&&second<end)b=clip.frames+size_t(second-offset)*rig.joint_count;
        offset=end;
    }
    if(!a||!b)return false;
    *out={a,b,rig.joint_count,fraction};return true;
}
} // namespace veingine::animation
