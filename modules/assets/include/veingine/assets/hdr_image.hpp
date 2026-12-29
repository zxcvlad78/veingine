#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {

// Linear nonnegative finite binary16 data, suitable for prefiltered
// environment radiance/irradiance and BRDF lookup images. No color-space
// conversion, mip generation or environment convolution is implicit.
inline constexpr char hdr_image_asset_kind[]="hdr_image";
inline constexpr uint32_t hdr_image_max_levels=32; // uint32_t dimensions
struct HdrImageShape {
    uint32_t width,height,levels,faces,channels; // faces: 1 (2D), 6 (square cube); channels: 1..4
};
struct HdrImageLevel {
    uint32_t width,height;
    size_t face_samples,offset; // offset in native uint16_t samples, not bytes
};
struct HdrImageData {
    HdrImageShape shape;
    const uint16_t *samples;
    size_t sample_count;
};
// Validates a complete, nonempty mip prefix. Each level is packed in
// +X,-X,+Y,-Y,+Z,-Z order for cubes, row-major interleaved channels; 2D
// has one face. Optional caller storage for exact level layout. No output
// changes on failure. Capacity is ignored when levels is null.
bool hdr_image_layout(HdrImageShape,HdrImageLevel *levels,uint32_t capacity,size_t *total_samples);
bool hdr_image_data_valid(const HdrImageData &);
// Native version 1: "VH16", LE u32 version=1, width,height,levels,faces,
// channels, followed by exactly the LE binary16 samples. Negative radiance
// (except signed zero), NaN/Inf, invalid shape/overflow, truncation and
// trailing bytes are rejected. Zero size means invalid/overflow.
// Encode supports overlapping output/source; invalid input never writes.
size_t hdr_image_native_size(HdrImageShape);
bool hdr_image_encode_native(const HdrImageData &,void *out,size_t capacity);
AssetError hdr_image_decode_native(const AssetInput &,AssetArena *,HdrImageData **out);
const void *hdr_image_asset_type_tag();
AssetLoader hdr_image_asset_loader(); // native CPU resident; variant must be zero

} // namespace veingine::assets
