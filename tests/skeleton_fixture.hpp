#pragma once
#include "veingine/assets/binary.hpp"
#include <string.h>

namespace skeleton_fixture {
namespace a=veingine::assets;
constexpr size_t record=57;
template<size_t N> void layout(uint8_t (&out)[N]){
    static_assert(N%record==0&&N/record<=26);
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0};
    for(uint32_t i=0;i<N/record;++i){
        auto *p=out+i*record;a::write_u32_le(p,i?i-1:UINT32_MAX);
        for(unsigned j=0;j<12;++j)a::write_f32_le(p+4+4*j,identity[j]);
        a::write_u32_le(p+52,1);p[56]=char('a'+i);
    }
}
template<size_t N> uint8_t *rig_header(uint8_t *out,const uint8_t (&bind)[N],uint32_t clips){
    memcpy(out,"VRIG",4);a::write_u32_le(out+4,2);a::write_u32_le(out+8,N/record);
    a::write_u32_le(out+12,clips);a::write_u32_le(out+16,N);
    memcpy(out+20,bind,N);return out+20+N;
}
} // namespace skeleton_fixture
