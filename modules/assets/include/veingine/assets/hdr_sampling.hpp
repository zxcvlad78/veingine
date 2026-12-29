#pragma once
#include "veingine/assets/hdr_image.hpp"

namespace veingine::assets {

// Nonnegative finite binary16, either sign of zero. The same predicate
// must replace the old codec-local sample_valid after integration.
inline constexpr bool hdr_half_valid(uint16_t bits){
    return (bits&0x7c00u)!=0x7c00u&&(!(bits&0x8000u)||!(bits&0x7fffu));
}
bool hdr_half_decode(uint16_t bits,float *out);
bool hdr_half_encode(float value,uint16_t *out); // nearest-even, rejects overflow

struct HdrDirection {double x{},y{},z{};};
struct HdrCubeSampler {
    HdrImageData data{};
    HdrImageLevel levels[hdr_image_max_levels]{};
};
// Initialize a borrowed immutable sampling view, without full mip cache.
// Source must remain live and unchanged; output unchanged on invalid input.
bool hdr_cube_sampler_init(const HdrImageData &,HdrCubeSampler *);
bool hdr_cube_texel_direction(uint32_t face,uint32_t side,uint32_t x,uint32_t y,HdrDirection *);
// Unit length not required. Explicit mip; linear filtering reprojects
// off-face tap centres to the nearest adjacent-face texel; deterministic
// corner tie policy. Not bit-identical GL seamless corner filtering.
bool hdr_cube_sample(const HdrCubeSampler &,HdrDirection,uint32_t level,float out[3]);

} // namespace veingine::assets
