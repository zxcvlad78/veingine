#include "veingine/assets/ibl_bake.hpp"
#include "veingine/memory/byte_range.hpp"
#include <math.h>
#include <stdint.h>

namespace veingine::assets {
namespace {
constexpr double pi=3.1415926535897932384626433832795;
bool add_size(size_t a,size_t b,size_t *out){if(a>SIZE_MAX-b)return false;*out=a+b;return true;}
bool add_work(uint64_t *total,size_t texels,uint32_t samples){
    if(!samples||texels>UINT64_MAX/samples)return false;
    const uint64_t count=uint64_t(texels)*samples;
    if(count>UINT64_MAX-*total)return false;
    *total+=count;return true;
}
bool separate(const memory::ByteRange *ranges,uint32_t count){
    for(uint32_t i=0;i<count;++i)for(uint32_t j=0;j<i;++j)
        if(!memory::disjoint(ranges[i],ranges[j]))return false;
    return true;
}
double dot(HdrDirection a,HdrDirection b){return a.x*b.x+a.y*b.y+a.z*b.z;}
HdrDirection cross(HdrDirection a,HdrDirection b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
HdrDirection scale(HdrDirection a,double s){return {a.x*s,a.y*s,a.z*s};}
struct Basis {HdrDirection x,y,z;};
Basis basis(HdrDirection n){
    const double ax=fabs(n.x),ay=fabs(n.y),az=fabs(n.z);
    const HdrDirection reference=ax<=ay&&ax<=az?HdrDirection{1,0,0}:ay<=az?HdrDirection{0,1,0}:HdrDirection{0,0,1};
    auto x=cross(reference,n);x=scale(x,1/sqrt(dot(x,x)));
    return {x,cross(n,x),n};
}
HdrDirection transform(Basis b,HdrDirection v){
    return {b.x.x*v.x+b.y.x*v.y+b.z.x*v.z,b.x.y*v.x+b.y.y*v.y+b.z.y*v.z,b.x.z*v.x+b.y.z*v.y+b.z.z*v.z};
}
double reverse_bits(uint32_t v){
    v=(v<<16)|(v>>16);
    v=((v&0x55555555u)<<1)|((v&0xaaaaaaaau)>>1);
    v=((v&0x33333333u)<<2)|((v&0xccccccccu)>>2);
    v=((v&0x0f0f0f0fu)<<4)|((v&0xf0f0f0f0u)>>4);
    v=((v&0x00ff00ffu)<<8)|((v&0xff00ff00u)>>8);
    return double(v)*(1.0/4294967296.0);
}
enum class SampleKind {cosine,ggx_half,ggx_reflected};
void samples(HdrDirection *out,uint32_t count,double roughness,SampleKind kind){
    const double alpha=roughness*roughness,a2=alpha*alpha;
    for(uint32_t i=0;i<count;++i){
        // Classical Hammersley i/n retains the pole sample; even n=1 has
        // nonzero specular support at the roughness=1 horizon limit.
        const double u=double(i)/count,phi=2*pi*reverse_bits(i);
        const double z=kind==SampleKind::cosine?sqrt(1-u):sqrt((1-u)/(1+(a2-1)*u));
        const double radius=sqrt(fmax(0.,1-z*z));
        const HdrDirection v{radius*cos(phi),radius*sin(phi),z};
        out[i]=kind==SampleKind::ggx_reflected?HdrDirection{2*z*v.x,2*z*v.y,2*z*z-1}:v;
    }
}
bool encode_average(double value,uint16_t *out){
    // Positive weighted mean of finite half source samples cannot exceed
    // 65504 mathematically; guard roundoff at the representable endpoint.
    if(!isfinite(value)||value<0)return false;
    return hdr_half_encode(float(fmin(65504.,value)),out);
}
bool bake_cube(const HdrCubeSampler &source,HdrImageShape shape,bool diffuse,uint32_t count,HdrDirection *scratch,uint16_t *output){
    HdrImageLevel levels[hdr_image_max_levels]{};size_t total{};
    if(!hdr_image_layout(shape,levels,hdr_image_max_levels,&total))return false;
    for(uint32_t l=0;l<shape.levels;++l){
        const bool mirror=!diffuse&&l==0;
        const double roughness=shape.levels>1?double(l)/(shape.levels-1):0;
        if(!mirror)samples(scratch,count,roughness,diffuse?SampleKind::cosine:SampleKind::ggx_reflected);
        const auto level=levels[l];
        for(uint32_t face=0;face<6;++face)for(uint32_t y=0;y<level.height;++y)for(uint32_t x=0;x<level.width;++x){
            HdrDirection n{};if(!hdr_cube_texel_direction(face,level.width,x,y,&n))return false;
            uint16_t *dst=output+level.offset+size_t(face)*level.face_samples+(size_t(y)*level.width+x)*3;
            if(mirror){
                float rgb[3]{};if(!hdr_cube_sample(source,n,0,rgb))return false;
                for(uint32_t c=0;c<3;++c)if(!hdr_half_encode(rgb[c],dst+c))return false;
                continue;
            }
            const Basis b=basis(n);double sum[3]{},sum_weight=0;
            for(uint32_t i=0;i<count;++i){
                const double weight=diffuse?1.:scratch[i].z;
                if(!(weight>0))continue;
                float rgb[3]{};if(!hdr_cube_sample(source,transform(b,scratch[i]),0,rgb))return false;
                for(uint32_t c=0;c<3;++c)sum[c]+=double(rgb[c])*weight;
                sum_weight+=weight;
            }
            if(!(sum_weight>0))return false;
            for(uint32_t c=0;c<3;++c)if(!encode_average(sum[c]/sum_weight,dst+c))return false;
        }
    }
    return true;
}
bool bake_lut(HdrImageShape shape,uint32_t count,HdrDirection *scratch,uint16_t *output){
    for(uint32_t y=0;y<shape.height;++y){
        // Match V335 material roughness clamping.
        const double roughness=fmax(.045,(double(y)+.5)/shape.height);
        const double alpha=roughness*roughness,a2=alpha*alpha;
        samples(scratch,count,roughness,SampleKind::ggx_half);
        for(uint32_t x=0;x<shape.width;++x){
            const double nv=(double(x)+.5)/shape.width;
            const HdrDirection v{sqrt(fmax(0.,1-nv*nv)),0,nv};
            double a=0,b=0;
            for(uint32_t i=0;i<count;++i){
                const auto h=scratch[i];
                const double vh=dot(v,h),nl=2*vh*h.z-nv;
                if(!(vh>0&&nl>0&&h.z>0))continue;
                const double ggx_v=nl*sqrt(nv*nv*(1-a2)+a2);
                const double ggx_l=nv*sqrt(nl*nl*(1-a2)+a2);
                const double vis=.5/fmax(ggx_v+ggx_l,1e-7);
                const double weight=4*vis*nl*vh/h.z;
                const double f=1-fmin(vh,1.),f2=f*f,fc=f2*f2*f;
                a+=(1-fc)*weight;b+=fc*weight;
            }
            uint16_t *dst=output+(size_t(y)*shape.width+x)*2;
            if(!hdr_half_encode(float(a/count),dst)||!hdr_half_encode(float(b/count),dst+1))return false;
        }
    }
    return true;
}
}
bool ibl_bake_layout(const IblBakeSettings &s,IblBakeLayout *out){
    if(!out||!s.diffuse_samples||!s.specular_samples||!s.brdf_samples||!s.max_evaluations)return false;
    IblBakeLayout next{};
    next.diffuse={s.diffuse_side,s.diffuse_side,1,6,3};
    next.radiance={s.radiance_side,s.radiance_side,s.radiance_levels,6,3};
    next.brdf={s.brdf_width,s.brdf_height,1,1,2};
    size_t ds{},rs{},bs{},total{};
    HdrImageLevel rad[hdr_image_max_levels]{};
    if(!hdr_image_layout(next.diffuse,nullptr,0,&ds)||!hdr_image_layout(next.radiance,rad,hdr_image_max_levels,&rs)||
       !hdr_image_layout(next.brdf,nullptr,0,&bs)||!add_size(ds,rs,&next.brdf_offset)||
       !add_size(next.brdf_offset,bs,&total)||total>SIZE_MAX/sizeof(uint16_t))return false;
    next.radiance_offset=ds;next.total_samples=total;
    if(!add_work(&next.evaluations,ds/3,s.diffuse_samples)||
       !add_work(&next.evaluations,rad[0].face_samples/3*6,1)||
       !add_work(&next.evaluations,rs/3-rad[0].face_samples/3*6,s.specular_samples)||
       !add_work(&next.evaluations,bs/2,s.brdf_samples)||next.evaluations>s.max_evaluations)return false;
    next.scratch_directions=s.diffuse_samples>s.brdf_samples?s.diffuse_samples:s.brdf_samples;
    if(s.radiance_levels>1&&next.scratch_directions<s.specular_samples)next.scratch_directions=s.specular_samples;
    if(next.scratch_directions>SIZE_MAX/sizeof(HdrDirection))return false;
    *out=next;return true;
}
bool ibl_bake(const HdrImageData &source,const IblBakeSettings &settings,uint16_t *output,size_t output_samples,
              HdrDirection *scratch,size_t scratch_count,IblBakeResult *result){
    const IblBakeSettings s=settings;
    const HdrImageData input=source;
    IblBakeLayout layout{};
    if(!ibl_bake_layout(s,&layout)||output_samples<layout.total_samples||scratch_count<layout.scratch_directions)return false;
    memory::ByteRange ranges[4]{};
    if(!input.sample_count||!layout.total_samples||!layout.scratch_directions||
       !memory::array_range(input.samples,input.sample_count,ranges)||
       !memory::array_range(output,layout.total_samples,ranges+1)||
       !memory::array_range(scratch,layout.scratch_directions,ranges+2)||
       !memory::array_range(result,1,ranges+3)||!separate(ranges,4))return false;
    HdrCubeSampler sampler{};if(!hdr_cube_sampler_init(input,&sampler))return false;
    if(!bake_cube(sampler,layout.diffuse,true,s.diffuse_samples,scratch,output)||
       !bake_cube(sampler,layout.radiance,false,s.specular_samples,scratch,output+layout.radiance_offset)||
       !bake_lut(layout.brdf,s.brdf_samples,scratch,output+layout.brdf_offset))return false;
    *result={{layout.diffuse,output,layout.radiance_offset},
             {layout.radiance,output+layout.radiance_offset,layout.brdf_offset-layout.radiance_offset},
             {layout.brdf,output+layout.brdf_offset,layout.total_samples-layout.brdf_offset}};
    return true;
}
} // namespace veingine::assets
