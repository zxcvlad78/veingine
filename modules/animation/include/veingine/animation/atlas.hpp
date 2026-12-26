#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::animation {
// Portable schema affinity independent of the native registered type.
inline constexpr char atlas_asset_kind[]="animation.atlas";
// Immutable, atlas-relative normalized UVs. Frame intervals are half-open;
// the final frame remains visible at the nonlooping endpoint.
struct AtlasRect { float u0,v0,u1,v1; };
struct AtlasFrame { double end_seconds; AtlasRect uv; };
struct AtlasClip { uint32_t frame_count; const AtlasFrame *frames; };
struct AtlasData { uint32_t clip_count; const AtlasClip *clips; };
// VATL, LE u32 version=1, clip_count; each clip: u32 frame_count,
// followed by frame_count records of f32 duration_seconds,u0,v0,u1,v1.
// Durations must be positive and cumulatively representable; UVs in [0,1]
// with positive area. No trailing bytes. Texture binding is independent.
const void *atlas_asset_type_tag();
assets::AssetLoader atlas_asset_loader();
bool atlas_clip_sample(const AtlasClip &,double time,bool loop,uint32_t *frame);
bool atlas_clip_advance(const AtlasClip &,double time,double delta,bool loop,
                        double *normalized_time,uint32_t *frame);
} // namespace veingine::animation
