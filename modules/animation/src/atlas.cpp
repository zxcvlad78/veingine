#include "veingine/animation/atlas.hpp"
#include "veingine/assets/binary.hpp"
#include "timeline.hpp"
#include <string.h>

namespace veingine::animation {
namespace {
uint8_t atlas_tag;
constexpr size_t word=sizeof(uint32_t),header=3*word,frame_bytes=5*sizeof(float);
bool decode_frame(const uint8_t *p,double prior,AtlasFrame *out){
    const float duration=assets::read_f32_le(p);
    const AtlasRect uv{assets::read_f32_le(p+word),assets::read_f32_le(p+2*word),
                       assets::read_f32_le(p+3*word),assets::read_f32_le(p+4*word)};
    const double end=prior+duration;
    if(!isfinite(duration)||duration<=0||!isfinite(end)||end<=prior||
       !(uv.u0>=0&&uv.v0>=0&&uv.u1<=1&&uv.v1<=1&&uv.u0<uv.u1&&uv.v0<uv.v1))return false;
    *out={end,uv};return true;
}
assets::AssetError decode(const assets::AssetInput &input,assets::AssetArena *arena,void *,void **out){
    using namespace assets;
    if(!arena||!out)return {ASSET_INVALID,0};
    if(!input.bytes||input.size<header||memcmp(input.bytes,"VATL",4)||read_u32_le(input.bytes+word)!=1)
        return {ASSET_DECODE,0};
    const uint32_t clips=read_u32_le(input.bytes+2*word);
    const uint8_t *cursor=input.bytes+header;
    size_t remaining=input.size-header,total=0;
    if(!clips||clips>remaining/(word+frame_bytes)||sizeof(AtlasClip)>SIZE_MAX/clips)return {ASSET_DECODE,0};
    // Validate shape, all finite authored values and exact length before any
    // resident allocation. Store only derived cumulative ends and UVs.
    for(uint32_t c=0;c<clips;++c){
        if(remaining<word)return {ASSET_DECODE,0};
        const auto count=read_u32_le(cursor);cursor+=word;remaining-=word;
        if(!count||count>remaining/frame_bytes||count>SIZE_MAX/sizeof(AtlasFrame)-total)
            return {ASSET_DECODE,0};
        double previous=0;
        for(uint32_t f=0;f<count;++f){
            AtlasFrame frame{};
            if(!decode_frame(cursor,previous,&frame))return {ASSET_DECODE,0};
            previous=frame.end_seconds;cursor+=frame_bytes;
        }
        remaining-=size_t(count)*frame_bytes;total+=count;
    }
    if(remaining)return {ASSET_DECODE,0};
    auto *data=static_cast<AtlasData *>(asset_allocate(arena,sizeof(AtlasData),alignof(AtlasData)));
    if(!data)return {asset_allocation_status(arena),0};
    auto *table=static_cast<AtlasClip *>(asset_allocate(arena,size_t(clips)*sizeof(AtlasClip),alignof(AtlasClip)));
    if(!table)return {asset_allocation_status(arena),0};
    auto *frames=static_cast<AtlasFrame *>(asset_allocate(arena,total*sizeof(AtlasFrame),alignof(AtlasFrame)));
    if(!frames)return {asset_allocation_status(arena),0};
    cursor=input.bytes+header;size_t offset=0;
    for(uint32_t c=0;c<clips;++c){
        const auto count=read_u32_le(cursor);cursor+=word;
        table[c]={count,frames+offset};double previous=0;
        for(uint32_t f=0;f<count;++f){
            auto &frame=frames[offset++];
            if(!decode_frame(cursor,previous,&frame))return {ASSET_DECODE,0};
            previous=frame.end_seconds;cursor+=frame_bytes;
        }
    }
    *data={clips,table};*out=data;return {ASSET_OK,0};
}
uint32_t sample(const AtlasClip &clip,double time){
    // Upper bound of ends: exact boundary selects the following frame.
    uint32_t lo=0,hi=clip.frame_count;
    while(lo<hi){
        const uint32_t mid=lo+(hi-lo)/2;
        if(time<clip.frames[mid].end_seconds)hi=mid;else lo=mid+1;
    }
    return lo<clip.frame_count?lo:clip.frame_count-1;
}
} // namespace
const void *atlas_asset_type_tag(){return &atlas_tag;}
assets::AssetLoader atlas_asset_loader(){return {decode,nullptr,nullptr,nullptr,atlas_asset_type_tag()};}
bool atlas_clip_sample(const AtlasClip &clip,double time,bool loop,uint32_t *frame){
    double normalized{};
    if(!frame||!clip.frames||!clip.frame_count||clip.frames[clip.frame_count-1].end_seconds<=0||
       !detail::normalize_time(clip.frames[clip.frame_count-1].end_seconds,time,loop,&normalized))return false;
    *frame=sample(clip,normalized);return true;
}
bool atlas_clip_advance(const AtlasClip &clip,double time,double delta,bool loop,double *out,uint32_t *frame){
    double normalized{};
    if(!out||!frame||!clip.frames||!clip.frame_count||clip.frames[clip.frame_count-1].end_seconds<=0||
       !detail::advance_time(clip.frames[clip.frame_count-1].end_seconds,time,delta,loop,&normalized))return false;
    *out=normalized;*frame=sample(clip,normalized);return true;
}
} // namespace veingine::animation
