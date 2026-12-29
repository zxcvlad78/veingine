#pragma once
#include "veingine/assets/hdr_sampling.hpp"

namespace veingine::assets {

// Offline pure CPU authoring. All dimensions and sample counts explicit,
// including max_evaluations to reject unbounded integration before writes.
struct IblBakeSettings {
    uint32_t diffuse_side{},radiance_side{},radiance_levels{},brdf_width{},brdf_height{};
    uint32_t diffuse_samples{},specular_samples{},brdf_samples{};
    uint64_t max_evaluations{};
};
struct IblBakeLayout {
    HdrImageShape diffuse{},radiance{},brdf{};
    size_t radiance_offset{},brdf_offset{},total_samples{},scratch_directions{};
    uint64_t evaluations{};
};
// Offsets and capacities in uint16_t samples (not bytes), scratch count in
// HdrDirection elements. Output unchanged on invalid shape or work budget.
bool ibl_bake_layout(const IblBakeSettings &,IblBakeLayout *);
struct IblBakeResult {HdrImageData diffuse{},radiance{},brdf{};};
// One caller-owned output span with three views, one reusable bounded
// sample scratch span. Source, output, scratch and result may not overlap.
// No allocation, no GL, no worker creation, no mutation on validation
// failure; all integration proceeds from a prevalidated cube sampler.
bool ibl_bake(const HdrImageData &,const IblBakeSettings &,uint16_t *output,size_t output_samples,
              HdrDirection *scratch,size_t scratch_count,IblBakeResult *);

} // namespace veingine::assets
