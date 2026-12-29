#include "veingine/assets/hdr_image.hpp"
#include "veingine/assets/hdr_sampling.hpp"
#include "veingine/assets/binary.hpp"
#include "internal.hpp"
#include <string.h>

namespace veingine::assets {
namespace {
constexpr size_t header_size=4+6*sizeof(uint32_t);
constexpr uint32_t version=1;
uint8_t hdr_tag;
bool samples_valid(const uint16_t *samples,size_t count){
    if(!samples)return false;
    for(size_t i=0;i<count;++i)if(!hdr_half_valid(samples[i]))return false;
    return true;
}
bool host_little_endian(){
    const uint16_t one=1;
    return *reinterpret_cast<const unsigned char *>(&one)==1;
}
bool multiply(size_t a,size_t b,size_t *out){
    if(b&&a>SIZE_MAX/b)return false;
    *out=a*b;return true;
}
AssetError decode(const AssetInput &in,AssetArena *arena,void *,void **out){
    HdrImageData *data{};
    const auto result=hdr_image_decode_native(in,arena,&data);
    if(result.status==ASSET_OK)*out=data;
    return result;
}
}

bool hdr_image_layout(HdrImageShape shape,HdrImageLevel *levels,uint32_t capacity,size_t *total_samples){
    if(!total_samples||!shape.width||!shape.height||!shape.levels||shape.levels>hdr_image_max_levels||
       (shape.faces!=1&&shape.faces!=6)||(shape.faces==6&&shape.width!=shape.height)||
       !shape.channels||shape.channels>4||(levels&&capacity<shape.levels))return false;
    HdrImageLevel staged[hdr_image_max_levels]{};
    uint32_t w=shape.width,h=shape.height;
    size_t total=0;
    constexpr size_t limit=(SIZE_MAX-header_size)/sizeof(uint16_t);
    for(uint32_t level=0;level<shape.levels;++level){
        size_t area{},face{},count{};
        if(!multiply(w,h,&area)||!multiply(area,shape.channels,&face)||!multiply(face,shape.faces,&count)||
           count>limit-total)return false;
        if(levels)staged[level]={w,h,face,total};
        total+=count;
        if(w==1&&h==1&&level+1<shape.levels)return false;
        w=w>1?w/2:1;h=h>1?h/2:1;
    }
    if(levels)memcpy(levels,staged,size_t(shape.levels)*sizeof(*levels));
    *total_samples=total;return true;
}
bool hdr_image_data_valid(const HdrImageData &data){
    size_t count{};
    return hdr_image_layout(data.shape,nullptr,0,&count)&&count==data.sample_count&&samples_valid(data.samples,count);
}
size_t hdr_image_native_size(HdrImageShape shape){
    size_t count{};
    return hdr_image_layout(shape,nullptr,0,&count)?header_size+count*sizeof(uint16_t):0;
}
bool hdr_image_encode_native(const HdrImageData &source,void *out,size_t capacity){
    const HdrImageData d=source;
    const size_t size=hdr_image_native_size(d.shape);
    if(!size||!out||capacity<size||d.sample_count!=(size-header_size)/sizeof(uint16_t)||
       !samples_valid(d.samples,d.sample_count))return false;
    auto *p=static_cast<uint8_t *>(out);
    auto *payload=p+header_size;
    memmove(payload,d.samples,d.sample_count*sizeof(uint16_t));
    if(!host_little_endian())for(size_t i=0;i<d.sample_count;++i){
        uint16_t v{};memcpy(&v,payload+i*2,sizeof(v));write_u16_le(payload+i*2,v);
    }
    memcpy(p,"VH16",4);
    write_u32_le(p+4,version);write_u32_le(p+8,d.shape.width);write_u32_le(p+12,d.shape.height);
    write_u32_le(p+16,d.shape.levels);write_u32_le(p+20,d.shape.faces);write_u32_le(p+24,d.shape.channels);
    return true;
}
AssetError hdr_image_decode_native(const AssetInput &in,AssetArena *arena,HdrImageData **out){
    if(!arena||!arena->server||!out)return {ASSET_INVALID,0};
    if(in.variant||!in.bytes||in.size<header_size||memcmp(in.bytes,"VH16",4)||read_u32_le(in.bytes+4)!=version)
        return {ASSET_DECODE,0};
    const HdrImageShape shape{read_u32_le(in.bytes+8),read_u32_le(in.bytes+12),read_u32_le(in.bytes+16),
                             read_u32_le(in.bytes+20),read_u32_le(in.bytes+24)};
    const size_t native_size=hdr_image_native_size(shape);
    if(!native_size||native_size!=in.size)return {ASSET_DECODE,0};
    const size_t bytes=native_size-header_size,count=bytes/sizeof(uint16_t);
    if(bytes>SIZE_MAX-sizeof(HdrImageData))return {ASSET_LIMIT,0};
    const auto *payload=in.bytes+header_size;
    for(size_t i=0;i<count;++i)if(!hdr_half_valid(read_u16_le(payload+i*2)))return {ASSET_DECODE,0};
    auto *data=static_cast<HdrImageData *>(asset_allocate(arena,sizeof(HdrImageData)+bytes,alignof(HdrImageData)));
    if(!data)return {asset_allocation_status(arena),0};
    auto *samples=reinterpret_cast<uint16_t *>(data+1);
    if(host_little_endian())memcpy(samples,payload,bytes);
    else for(size_t i=0;i<count;++i)samples[i]=read_u16_le(payload+i*2);
    *data={shape,samples,count};*out=data;
    return {ASSET_OK,0};
}
const void *hdr_image_asset_type_tag(){return &hdr_tag;}
AssetLoader hdr_image_asset_loader(){return {decode,nullptr,nullptr,nullptr,hdr_image_asset_type_tag()};}

} // namespace veingine::assets
