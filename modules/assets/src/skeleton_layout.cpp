#include "veingine/assets/skeleton_layout.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <string.h>

namespace veingine::assets {
namespace {
constexpr uint32_t max_joints=1024; // CPU import validation budget
constexpr uint32_t max_key_bytes=127;
constexpr size_t record_header=56;
struct Key {const uint8_t *text;uint32_t size;};
void append(SkeletonLayoutId &id,uint8_t byte){
    // Stable non-cryptographic identity over canonical wire values. These
    // constants describe the format, not gameplay or content.
    id.low=(id.low^byte)*UINT64_C(1099511628211);
    id.high=(id.high^byte)*UINT64_C(14029467366897019727);
}
void append_word(SkeletonLayoutId &id,uint32_t word){
    for(unsigned b=0;b<4;++b)append(id,uint8_t(word>>(8*b)));
}
bool invertible(const float (&m)[12]){
    const double a=m[0],b=m[1],c=m[2],d=m[4],e=m[5],f=m[6],g=m[8],h=m[9],i=m[10];
    return a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g)!=0;
}
}
bool skeleton_layout_decode(SkeletonLayoutWire wire,uint32_t count,SkeletonLayoutId *out){
    if(!out||!wire.bytes||!count||count>max_joints||count>wire.size/(record_header+1))return false;
    Key keys[max_joints];
    SkeletonLayoutId id{UINT64_C(14695981039346656037),UINT64_C(11400714785074694791)};
    // Version the hash domain independently of the file wrappers.
    append_word(id,UINT32_C(0x32594b53)); // SKY2 in LE
    append_word(id,count);
    size_t cursor=0;
    for(uint32_t n=0;n<count;++n){
        if(wire.size-cursor<record_header)return false;
        const auto *p=wire.bytes+cursor;
        const auto parent=read_u32_le(p);
        if(parent!=UINT32_MAX&&parent>=n)return false;
        append_word(id,parent);
        float bind[12];
        for(unsigned i=0;i<12;++i){
            const auto *scalar=p+4+i*4;
            const auto value=read_f32_le(scalar);
            if(!isfinite(value))return false;
            bind[i]=value;append_word(id,value==0?0:read_u32_le(scalar));
        }
        if(!invertible(bind))return false;
        const auto length=read_u32_le(p+52);
        cursor+=record_header;
        if(!length||length>max_key_bytes||length>wire.size-cursor)return false;
        const auto *key=wire.bytes+cursor;
        for(uint32_t k=0;k<n;++k)
            if(keys[k].size==length&&!memcmp(keys[k].text,key,length))return false;
        append_word(id,length);
        for(uint32_t k=0;k<length;++k){
            const auto c=key[k];
            if(c<0x21||c>0x7e)return false;
            append(id,c);
        }
        keys[n]={key,length};cursor+=length;
    }
    if(cursor!=wire.size||!skeleton_layout_known(id))return false;
    *out=id;return true;
}
} // namespace veingine::assets
