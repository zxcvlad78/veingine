#include "veingine/animation/asset.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <string.h>

namespace veingine::animation {
namespace {
uint8_t rig_tag;
constexpr size_t word = sizeof(uint32_t);
constexpr size_t matrix_bytes = 12 * sizeof(float);
constexpr size_t joint_bytes = word + matrix_bytes;
constexpr size_t header_bytes = 2 * word;
constexpr size_t header_v2 = 5 * word;
constexpr size_t clip_header_bytes = 2 * word;
bool read_matrix(const uint8_t *p, AffineMatrix &out) {
    for (unsigned i = 0; i < 12; ++i) {
        out.values[i] = assets::read_f32_le(p + i * sizeof(float));
        if (!isfinite(out.values[i])) return false;
    }
    return true;
}
bool invertible(const AffineMatrix &m) {
    const double a = m.values[0], b = m.values[1], c = m.values[2],
                 d = m.values[4], e = m.values[5], f = m.values[6],
                 g = m.values[8], h = m.values[9], i = m.values[10];
    return a*(e*i-f*h) - b*(d*i-f*g) + c*(d*h-e*g) != 0;
}
assets::AssetError decode(const assets::AssetInput &input, assets::AssetArena *arena, void *, void **out) {
    using namespace assets;
    if (!arena || !out) return {ASSET_INVALID,0};
    if (!input.bytes || input.size < header_bytes) return {ASSET_DECODE,0};
    const bool versioned=!memcmp(input.bytes,"VRIG",4);
    if(versioned&&(input.size<header_v2||read_u32_le(input.bytes+4)!=2))return {ASSET_DECODE,0};
    const size_t header=versioned?header_v2:header_bytes;
    const auto *counts=input.bytes+(versioned?2*word:0);
    const uint32_t joints=read_u32_le(counts),clips=read_u32_le(counts+word);
    const uint8_t *cursor=input.bytes+header;
    size_t remaining=input.size-header;
    if(!joints||!clips||joints>remaining/joint_bytes||sizeof(Joint)>SIZE_MAX/joints)return {ASSET_DECODE,0};
    const uint8_t *joint_start=cursor;
    const size_t layout_bytes=versioned?read_u32_le(input.bytes+4*word):size_t(joints)*joint_bytes;
    SkeletonLayoutId layout{};
    if(layout_bytes>remaining||(versioned&&!skeleton_layout_decode({cursor,layout_bytes},joints,&layout)))
        return {ASSET_DECODE,0};
    cursor+=layout_bytes;remaining-=layout_bytes;
    if (clips > remaining / clip_header_bytes || sizeof(Clip) > SIZE_MAX / clips)
        return {ASSET_DECODE,0};
    // Validate all frame counts and exact total input before any arena allocation.
    const uint8_t *clip_start = cursor;
    size_t total = 0;
    for (uint32_t k = 0; k < clips; ++k) {
        if (remaining < clip_header_bytes) return {ASSET_DECODE,0};
        const uint32_t frames = read_u32_le(cursor);
        const float rate = read_f32_le(cursor+word);
        cursor += clip_header_bytes;
        remaining -= clip_header_bytes;
        if (!frames || !isfinite(rate) || rate <= 0 || frames > remaining / matrix_bytes / joints)
            return {ASSET_DECODE,0};
        const size_t count = size_t(frames)*joints;
        if (count > SIZE_MAX / sizeof(AffineMatrix) - total) return {ASSET_DECODE,0};
        total += count;
        cursor += count*matrix_bytes;
        remaining -= count*matrix_bytes;
    }
    if (remaining) return {ASSET_DECODE,0};
    auto *rig = static_cast<RigData *>(asset_allocate(arena,sizeof(RigData),alignof(RigData)));
    if (!rig) return {asset_allocation_status(arena),0};
    auto *joint_data = static_cast<Joint *>(asset_allocate(arena,size_t(joints)*sizeof(Joint),alignof(Joint)));
    if (!joint_data) return {asset_allocation_status(arena),0};
    auto *clip_data = static_cast<Clip *>(asset_allocate(arena,size_t(clips)*sizeof(Clip),alignof(Clip)));
    if (!clip_data) return {asset_allocation_status(arena),0};
    auto *palettes = static_cast<AffineMatrix *>(asset_allocate(arena,total*sizeof(AffineMatrix),alignof(AffineMatrix)));
    if (!palettes) return {asset_allocation_status(arena),0};
    cursor = joint_start;
    for (uint32_t k = 0; k < joints; ++k) {
        auto &joint = joint_data[k];
        joint.parent = read_u32_le(cursor);
        if ((joint.parent != root_joint && joint.parent >= k) ||
            !read_matrix(cursor+word,joint.inverse_bind) || !invertible(joint.inverse_bind))
            return {ASSET_DECODE,0};
        cursor+=joint_bytes+(versioned?word+read_u32_le(cursor+joint_bytes):0);
    }
    cursor = clip_start;
    size_t offset = 0;
    for (uint32_t k = 0; k < clips; ++k) {
        auto &clip = clip_data[k];
        clip = {read_u32_le(cursor),read_f32_le(cursor+word),palettes+offset};
        cursor += clip_header_bytes;
        const size_t count = size_t(clip.frame_count)*joints;
        for (size_t j = 0; j < count; ++j) {
            if (!read_matrix(cursor,palettes[offset+j])) return {ASSET_DECODE,0};
            cursor += matrix_bytes;
        }
        offset += count;
    }
    *rig = {joints,clips,joint_data,clip_data,layout,input.size,crc32c(input.bytes,input.size)};
    *out = rig;
    return {ASSET_OK,0};
}
} // namespace
const void *rig_asset_type_tag() { return &rig_tag; }
assets::AssetLoader rig_asset_loader() { return {decode,nullptr,nullptr,nullptr,rig_asset_type_tag()}; }
} // namespace veingine::animation
