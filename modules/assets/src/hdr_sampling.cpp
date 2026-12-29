#include "veingine/assets/hdr_sampling.hpp"
#include <float.h>
#include <math.h>
#include <string.h>

namespace veingine::assets {
namespace {
static_assert(sizeof(float)==sizeof(uint32_t)&&FLT_RADIX==2&&FLT_MANT_DIG==24&&FLT_MAX_EXP==128);
float decode_valid(uint16_t h){
    uint32_t bits{};
    const unsigned exponent=(h>>10)&31u,mantissa=h&1023u;
    if(!exponent){
        if(mantissa)return ldexpf(float(mantissa),-24);
        bits=uint32_t(h&0x8000u)<<16;
    }else bits=(uint32_t(exponent+112u)<<23)|(uint32_t(mantissa)<<13);
    float value{};memcpy(&value,&bits,sizeof(value));return value;
}
uint32_t round_shift_even(uint32_t bits,unsigned shift){
    const uint32_t top=bits>>shift,mask=(uint32_t(1)<<shift)-1,tail=bits&mask,halfway=uint32_t(1)<<(shift-1);
    return top+uint32_t(tail>halfway||(tail==halfway&&(top&1u)));
}
struct Projection {uint32_t face;double u,v;};
bool finite(HdrDirection v){return isfinite(v.x)&&isfinite(v.y)&&isfinite(v.z);}
bool project(HdrDirection v,Projection *out){
    if(!finite(v))return false;
    const double ax=fabs(v.x),ay=fabs(v.y),az=fabs(v.z);
    uint32_t face{};double s{},t{},major{};
    if(ax>=ay&&ax>=az){major=ax;if(v.x>=0){face=0;s=-v.z;t=-v.y;}else{face=1;s=v.z;t=-v.y;}}
    else if(ay>=az){major=ay;if(v.y>=0){face=2;s=v.x;t=v.z;}else{face=3;s=v.x;t=-v.z;}}
    else{major=az;if(v.z>=0){face=4;s=v.x;t=-v.y;}else{face=5;s=-v.x;t=-v.y;}}
    if(!(major>0))return false;
    *out={face,(s/major+1)*.5,(t/major+1)*.5};return true;
}
HdrDirection unproject(uint32_t face,double s,double t){
    switch(face){
    case 0:return {1,-t,-s};
    case 1:return {-1,-t,s};
    case 2:return {s,1,t};
    case 3:return {s,-1,-t};
    case 4:return {s,-t,1};
    default:return {-s,-t,-1}; // validated face 5
    }
}
double coordinate(int64_t v,uint32_t side){return 2*(double(v)+.5)/double(side)-1;}
uint32_t nearest_texel(double uv,uint32_t side){
    const double p=floor(uv*double(side));
    return p<=0?0:p>=double(side)?side-1:uint32_t(p);
}
const uint16_t *tap(const HdrCubeSampler &sampler,const HdrImageLevel &l,uint32_t face,int64_t x,int64_t y){
    const auto side=l.width;
    if(x<0||y<0||x>=int64_t(side)||y>=int64_t(side)){
        Projection projection{};
        const auto v=unproject(face,coordinate(x,side),coordinate(y,side));
        project(v,&projection);
        face=projection.face;x=nearest_texel(projection.u,side);y=nearest_texel(projection.v,side);
    }
    const size_t channels=sampler.data.shape.channels;
    return sampler.data.samples+l.offset+size_t(face)*l.face_samples+(size_t(y)*side+size_t(x))*channels;
}
}
bool hdr_half_decode(uint16_t bits,float *out){
    if(!out||!hdr_half_valid(bits))return false;
    *out=decode_valid(bits);return true;
}
bool hdr_half_encode(float value,uint16_t *out){
    if(!out||!isfinite(value)||value<0||value>65504.f)return false;
    uint32_t bits{};memcpy(&bits,&value,sizeof(bits));
    const uint32_t exponent=(bits>>23)&255u,mantissa=bits&0x7fffffu;
    uint16_t result{};
    if(exponent>=113u){
        const uint32_t rounded=round_shift_even(mantissa,13);
        result=uint16_t(((exponent-112u)<<10)+rounded);
    }else if(exponent>=102u)result=uint16_t(round_shift_even(mantissa|0x800000u,126u-exponent));
    if(!result&&(bits&0x80000000u))result=0x8000u;
    *out=result;return true;
}
bool hdr_cube_sampler_init(const HdrImageData &data,HdrCubeSampler *out){
    if(!out||data.shape.faces!=6||(data.shape.channels!=3&&data.shape.channels!=4)||!hdr_image_data_valid(data))return false;
    HdrCubeSampler next{};size_t count{};
    if(!hdr_image_layout(data.shape,next.levels,hdr_image_max_levels,&count))return false;
    next.data=data;*out=next;return true;
}
bool hdr_cube_texel_direction(uint32_t face,uint32_t side,uint32_t x,uint32_t y,HdrDirection *out){
    if(!out||face>=6||!side||x>=side||y>=side)return false;
    auto d=unproject(face,coordinate(x,side),coordinate(y,side));
    const double inverse=1/sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
    *out={d.x*inverse,d.y*inverse,d.z*inverse};return true;
}
bool hdr_cube_sample(const HdrCubeSampler &sampler,HdrDirection direction,uint32_t level,float out[3]){
    if(!out||!sampler.data.samples||level>=sampler.data.shape.levels||level>=hdr_image_max_levels)return false;
    Projection p{};if(!project(direction,&p))return false;
    const auto &l=sampler.levels[level];
    if(!l.width||l.width!=l.height)return false;
    const double x=p.u*l.width-.5,y=p.v*l.height-.5;
    const int64_t x0=int64_t(floor(x)),y0=int64_t(floor(y));
    const double fx=x-double(x0),fy=y-double(y0);
    const auto *a=tap(sampler,l,p.face,x0,y0),*b=tap(sampler,l,p.face,x0+1,y0);
    const auto *c=tap(sampler,l,p.face,x0,y0+1),*d=tap(sampler,l,p.face,x0+1,y0+1);
    for(uint32_t i=0;i<3;++i){
        const double top=decode_valid(a[i])*(1-fx)+decode_valid(b[i])*fx;
        const double bottom=decode_valid(c[i])*(1-fx)+decode_valid(d[i])*fx;
        out[i]=float(top*(1-fy)+bottom*fy);
    }
    return true;
}
} // namespace veingine::assets
