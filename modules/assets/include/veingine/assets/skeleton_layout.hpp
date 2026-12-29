#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::assets {
// Content identity for ordered bind layouts, not an authentication primitive.
// Zero/zero explicitly denotes legacy data with unknown compatibility.
struct SkeletonLayoutId { uint64_t low{},high{}; };
inline bool skeleton_layout_known(SkeletonLayoutId id){return id.low||id.high;}
inline bool skeleton_layout_matches(SkeletonLayoutId a,SkeletonLayoutId b){
    return skeleton_layout_known(a)&&a.low==b.low&&a.high==b.high;
}
// V2 payload block, repeated joint_count times in palette order:
// LE u32 parent (UINT32_MAX root), 12 LE f32 row-major global inverse bind,
// LE u32 key length, key bytes. Stable keys are 1..127 printable ASCII bytes.
// No duplicate keys, trailing bytes, non-finite or singular binds. Parent
// precedes child. Binary32 -0/+0 are one canonical value. Clip data is absent.
// CPU import policy deliberately bounds joints to 1024 per asset.
struct SkeletonLayoutWire { const uint8_t *bytes{};size_t size{}; };
bool skeleton_layout_decode(SkeletonLayoutWire,uint32_t joint_count,SkeletonLayoutId *);
} // namespace veingine::assets
