#pragma once
#include "depth_order.hpp"
#include "veingine/renderer3d/particle.hpp"
#include <math.h>

namespace veingine::renderer3d::detail {
// Caller owns count-entry key and sprite buffers and 2*count indices. The
// output aliases the source for an already ordered batch, otherwise the
// scratch sprites. No GL dependency, heap allocation, or input mutation.
inline bool particle_order(const ParticleSprite *sprites,uint32_t count,Vec3 eye,const Matrix4 &orientation,
                           bool binary64,void *keys,uint32_t *indices,ParticleSprite *scratch,
                           const ParticleSprite **out){
    bool ordered=true;double previous=INFINITY;uint64_t difference=0;
    for(uint32_t i=0;i<count;++i){
        if(!particle_sprite_valid(sprites[i]))return false;
        const auto &c=sprites[i].center;
        const double depth=-(double(orientation.values[2])*(double(c.x)-eye.x)+
            double(orientation.values[6])*(double(c.y)-eye.y)+double(orientation.values[10])*(double(c.z)-eye.z));
        if(!isfinite(depth))return false;
        ordered&=previous>=depth;previous=depth;
        if(binary64){
            auto *encoded=static_cast<uint64_t *>(keys);
            encoded[i]=descending_depth_bits(depth);difference|=encoded[i]^encoded[0];
        }
        else static_cast<double *>(keys)[i]=depth;
    }
    if(ordered){*out=sprites;return true;}
    const auto *order=binary64?sort_depth_keys(static_cast<const uint64_t *>(keys),count,indices,false,difference):
        sort_depth_comparison(static_cast<const double *>(keys),count,indices,false);
    for(uint32_t i=0;i<count;++i)scratch[i]=sprites[order[i]];
    *out=scratch;return true;
}
} // namespace veingine::renderer3d::detail
