#pragma once
#include "depth_order.hpp"
#include "particle_visibility.hpp"
#include <math.h>

namespace veingine::renderer3d::detail {
// Caller owns count-entry key and sprite buffers and 2*count indices.
// Optional visibility compactly indexes original rows, never copies a
// fully retained ordered input. Every source sprite is validated first in
// the traversal, even if it cannot contribute pixels. No input mutation.
template<bool Cull>
inline bool particle_prepare(const ParticleSprite *sprites,uint32_t count,Vec3 eye,const Matrix4 &orientation,
                             const ParticleVisibility *visibility,bool binary64,void *keys,uint32_t *indices,
                             ParticleSprite *scratch,const ParticleSprite **out,uint32_t *retained){
    bool ordered=true;double previous=INFINITY;uint64_t difference=0,first_key=0;
    uint32_t visible=0;
    for(uint32_t i=0;i<count;++i){
        if(!particle_sprite_valid(sprites[i]))return false;
        if constexpr(Cull){
            if(sprites[i].color[3]==0||!particle_visible(*visibility,sprites[i]))continue;
            indices[visible]=i;
        }
        const auto &c=sprites[i].center;
        const double depth=-(double(orientation.values[2])*(double(c.x)-eye.x)+
            double(orientation.values[6])*(double(c.y)-eye.y)+double(orientation.values[10])*(double(c.z)-eye.z));
        if(!isfinite(depth))return false;
        ordered&=previous>=depth;previous=depth;
        if(binary64){
            auto *encoded=static_cast<uint64_t *>(keys);
            encoded[i]=descending_depth_bits(depth);
            if(!visible)first_key=encoded[i];
            difference|=encoded[i]^first_key;
        }
        else static_cast<double *>(keys)[i]=depth;
        ++visible;
    }
    if(!visible||(ordered&&visible==count)){*out=sprites;*retained=visible;return true;}
    const uint32_t *order{};
    if constexpr(Cull){
        order=ordered?indices:binary64?sort_depth_indices(static_cast<const uint64_t *>(keys),visible,
                            indices,indices+visible,false,difference):
                            sort_depth_comparison_indices(static_cast<const double *>(keys),visible,indices,false);
    }else{
        order=binary64?sort_depth_keys(static_cast<const uint64_t *>(keys),count,indices,false,difference):
                            sort_depth_comparison(static_cast<const double *>(keys),count,indices,false);
    }
    for(uint32_t i=0;i<visible;++i)scratch[i]=sprites[order[i]];
    *out=scratch;*retained=visible;return true;
}
inline bool particle_order(const ParticleSprite *sprites,uint32_t count,Vec3 eye,const Matrix4 &orientation,
                           bool binary64,void *keys,uint32_t *indices,ParticleSprite *scratch,
                           const ParticleSprite **out){
    uint32_t retained{};
    return particle_prepare<false>(sprites,count,eye,orientation,nullptr,binary64,keys,indices,scratch,out,&retained);
}
} // namespace veingine::renderer3d::detail
