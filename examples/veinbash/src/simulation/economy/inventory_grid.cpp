#include "simulation/economy/inventory_grid.hpp"
#include <string.h>

namespace veingine::examples::veinbash {
bool storage_grid_word_count(StorageGrid layout,size_t *out){
    if(!out||!storage_grid_valid(layout))return false;
    const uint64_t words=(uint64_t(layout.width)*layout.height+63)/64;
    if(words>SIZE_MAX/sizeof(uint64_t))return false;
    *out=size_t(words);return true;
}
namespace {
bool scratch_valid(StorageGridScratch scratch,size_t *required=nullptr){
    size_t count{};
    if(!scratch.words||!storage_grid_word_count(scratch.layout,&count)||scratch.word_count<count)return false;
    if(required)*required=count;
    return true;
}
bool rectangle(StorageGrid layout,const StorageFootprint &shape,StoragePlacement placement,uint32_t *width,uint32_t *height){
    if(!storage_footprint_valid(shape)||(placement.rotated&&!shape.rotatable))return false;
    const uint32_t w=placement.rotated?shape.height:shape.width;
    const uint32_t h=placement.rotated?shape.width:shape.height;
    if(w>layout.width||h>layout.height||placement.x>layout.width-w||placement.y>layout.height-h)return false;
    *width=w;*height=h;return true;
}
uint64_t mask(uint32_t offset,uint32_t count){
    // Full words avoid shifting by the word width.
    return (count==64?UINT64_MAX:((UINT64_C(1)<<count)-1))<<offset;
}
template<bool claim> bool visit(StorageGridScratch scratch,StoragePlacement placement,uint32_t width,uint32_t height){
    for(uint32_t row=0;row<height;++row){
        uint64_t bit=uint64_t(placement.y+row)*scratch.layout.width+placement.x;
        uint32_t remaining=width;
        while(remaining){
            const auto offset=uint32_t(bit%64);
            const uint32_t available=64-offset;
            const uint32_t count=remaining<available?remaining:available;
            const uint64_t bits=mask(offset,count);
            auto &word=scratch.words[bit/64];
            if constexpr(claim)word|=bits;
            else if(word&bits)return false;
            bit+=count;remaining-=count;
        }
    }
    return true;
}
bool fits_valid(StorageGridScratch scratch,const StorageFootprint &shape,StoragePlacement placement){
    uint32_t w{},h{};
    return rectangle(scratch.layout,shape,placement,&w,&h)&&visit<false>(scratch,placement,w,h);
}
}
bool storage_grid_reset(StorageGridScratch scratch){
    size_t count{};
    if(!scratch_valid(scratch,&count))return false;
    memset(scratch.words,0,count*sizeof(*scratch.words));return true;
}
bool storage_grid_fits(StorageGridScratch scratch,const StorageFootprint &shape,StoragePlacement placement){
    return scratch_valid(scratch)&&fits_valid(scratch,shape,placement);
}
bool storage_grid_claim(StorageGridScratch scratch,const StorageFootprint &shape,StoragePlacement placement){
    uint32_t w{},h{};
    if(!scratch_valid(scratch)||!rectangle(scratch.layout,shape,placement,&w,&h)||!visit<false>(scratch,placement,w,h))return false;
    return visit<true>(scratch,placement,w,h);
}
bool storage_grid_find(StorageGridScratch scratch,const StorageFootprint &shape,StoragePlacement *out){
    if(!out||!scratch_valid(scratch)||!storage_footprint_valid(shape))return false;
    const bool normal=shape.width<=scratch.layout.width&&shape.height<=scratch.layout.height;
    const bool rotated=shape.rotatable&&shape.width!=shape.height&&shape.height<=scratch.layout.width&&shape.width<=scratch.layout.height;
    if(!normal&&!rotated)return false;
    const uint32_t max_x=normal&&rotated?(shape.width<shape.height?scratch.layout.width-shape.width:scratch.layout.width-shape.height):
        scratch.layout.width-(normal?shape.width:shape.height);
    const uint32_t max_y=normal&&rotated?(shape.height<shape.width?scratch.layout.height-shape.height:scratch.layout.height-shape.width):
        scratch.layout.height-(normal?shape.height:shape.width);
    for(uint32_t y=0;y<=max_y;++y)for(uint32_t x=0;x<=max_x;++x){
        if(normal&&fits_valid(scratch,shape,{x,y,false})){*out={x,y,false};return true;}
        if(rotated&&fits_valid(scratch,shape,{x,y,true})){*out={x,y,true};return true;}
    }
    return false;
}
}
