#include "veingine/assets/ibl_bake.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

namespace a=veingine::assets;
namespace {
void check(bool value,const char *label){
    if(!value){fprintf(stderr,"IBL bake: %s\n",label);exit(1);}
}
constexpr double pi=3.1415926535897932384626433832795;
void half_test(){
    for(uint32_t h=0;h<0x7c00u;++h){
        float v{};uint16_t out{};
        const unsigned exponent=(h>>10)&31u,mantissa=h&1023u;
        const double expected=exponent?ldexp(1.+double(mantissa)/1024,int(exponent)-15):ldexp(double(mantissa),-24);
        check(a::hdr_half_decode(uint16_t(h),&v)&&double(v)==expected&&a::hdr_half_encode(v,&out)&&out==h,"all finite positive binary16 exact");
    }
    float z{};uint16_t zh{};
    check(a::hdr_half_decode(0x8000,&z)&&signbit(z)&&a::hdr_half_encode(z,&zh)&&zh==0x8000,"negative zero");
    check(a::hdr_half_encode(1+ldexpf(1,-11),&zh)&&zh==0x3c00&&
          a::hdr_half_encode(1+ldexpf(3,-11),&zh)&&zh==0x3c02,"nearest-even ties");
    check(a::hdr_half_encode(ldexpf(1,-25),&zh)&&zh==0&&
          a::hdr_half_encode(nextafterf(ldexpf(1,-25),1),&zh)&&zh==1,"subnormal tie");
    float invalid=123;zh=123;
    check(!a::hdr_half_decode(0x7c00,&invalid)&&invalid==123&&!a::hdr_half_decode(0x8001,&invalid)&&
          !a::hdr_half_decode(0x7e00,&invalid)&&!a::hdr_half_encode(-1,&zh)&&zh==123&&
          !a::hdr_half_encode(INFINITY,&zh)&&!a::hdr_half_encode(NAN,&zh)&&!a::hdr_half_encode(65536,&zh),"invalid input unchanged");
}
constexpr uint32_t source_side=32;
constexpr size_t source_count=source_side*source_side*6*3;
void fill(uint16_t *source,bool constant){
    for(uint32_t f=0;f<6;++f)for(uint32_t y=0;y<source_side;++y)for(uint32_t x=0;x<source_side;++x){
        a::HdrDirection n{};check(a::hdr_cube_texel_direction(f,source_side,x,y,&n),"source direction");
        const double values[]{constant?4.:1.+.5*n.x,constant?2.:1.+.5*n.y,constant?.5:1.+.5*n.z};
        for(uint32_t c=0;c<3;++c)check(a::hdr_half_encode(float(values[c]),source+((size_t(f)*source_side+y)*source_side+x)*3+c),"source quantize");
    }
}
double brdf_reference(double nv,double rough,bool bias){
    // Independent midpoint quadrature of incoming hemisphere in solid angle,
    // not the production importance-sampled own Hammersley path.
    constexpr uint32_t polar=256,azimuth=512;
    const double vx=sqrt(1-nv*nv),alpha=rough*rough,a2=alpha*alpha;
    double sum=0;
    for(uint32_t i=0;i<polar;++i){
        const double nl=(double(i)+.5)/polar,radius=sqrt(1-nl*nl);
        for(uint32_t j=0;j<azimuth;++j){
            const double phi=2*pi*(double(j)+.5)/azimuth;
            const double hx=vx+radius*cos(phi),hy=radius*sin(phi),hz=nv+nl;
            const double norm=sqrt(hx*hx+hy*hy+hz*hz),nh=hz/norm,vh=fmin((vx*hx+nv*hz)/norm,1.);
            const double den=nh*nh*(a2-1)+1,D=a2/(pi*den*den);
            const double gv=nl*sqrt(nv*nv*(1-a2)+a2),gl=nv*sqrt(nl*nl*(1-a2)+a2);
            const double V=.5/fmax(gv+gl,1e-7),fc=pow(1-vh,5);
            sum+=D*V*nl*(bias?fc:1-fc);
        }
    }
    return 2*pi*sum/double(polar*azimuth);
}
float decode(uint16_t h){float v{};check(a::hdr_half_decode(h,&v),"native output half finite");return v;}
void scale_test(){
    auto *source=static_cast<uint16_t *>(malloc(source_count*sizeof(uint16_t)));
    check(source!=nullptr,"scale source");fill(source,true);
    const a::HdrImageData input{{source_side,source_side,1,6,3},source,source_count};
    const uint32_t sizes[]{64,128};
    for(uint32_t side:sizes){
        uint32_t levels=1;for(uint32_t n=side;n>1;n/=2)++levels;
        const a::IblBakeSettings settings{side/4,side,levels,side,side,128,256,512,100000000};
        a::IblBakeLayout layout{};check(a::ibl_bake_layout(settings,&layout),"scale layout");
        auto *out=static_cast<uint16_t *>(malloc(layout.total_samples*sizeof(uint16_t)));
        auto *scratch=static_cast<a::HdrDirection *>(malloc(layout.scratch_directions*sizeof(a::HdrDirection)));
        a::IblBakeResult result{};check(out&&scratch,"scale storage");
        const auto start=clock();
        check(a::ibl_bake(input,settings,out,layout.total_samples,scratch,layout.scratch_directions,&result),"scale integration");
        const double ms=double(clock()-start)*1000/CLOCKS_PER_SEC;
        const uint16_t constant[]{0x4400,0x4000,0x3800};
        for(size_t i=0;i<result.diffuse.sample_count;++i)check(result.diffuse.samples[i]==constant[i%3],"scaled diffuse constant");
        for(size_t i=0;i<result.radiance.sample_count;++i)check(result.radiance.samples[i]==constant[i%3],"scaled radiance constant");
        check(a::hdr_image_data_valid(result.brdf),"scaled LUT valid");
        printf("radiance %u, %u mips, diffuse %u, LUT %u, eval %llu, output %zu B, scratch %zu B, process CPU %.3f ms\n",
               side,levels,settings.diffuse_side,side,(unsigned long long)layout.evaluations,
               layout.total_samples*sizeof(uint16_t),layout.scratch_directions*sizeof(a::HdrDirection),ms);
        free(scratch);free(out);
    }
    free(source);
}
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--scale")){scale_test();return 0;}
    check(argc==1,"usage: ibl_bake_test [--scale]");
    half_test();
    auto *source=static_cast<uint16_t *>(malloc(source_count*sizeof(uint16_t)));
    check(source!=nullptr,"source allocation");
    const a::HdrImageData input{{source_side,source_side,1,6,3},source,source_count};
    const a::IblBakeSettings settings{4,source_side,6,8,8,512,512,2048,20000000};
    a::IblBakeLayout layout{};
    check(a::ibl_bake_layout(settings,&layout),"checked work/layout");
    auto exact=settings;exact.max_evaluations=layout.evaluations;
    a::IblBakeLayout same{};check(a::ibl_bake_layout(exact,&same)&&same.evaluations==layout.evaluations,"exact work accepted");
    --exact.max_evaluations;check(!a::ibl_bake_layout(exact,&same)&&same.evaluations==layout.evaluations,"budget rejection unchanged");
    auto *out=static_cast<uint16_t *>(malloc(layout.total_samples*sizeof(uint16_t)));
    auto *scratch=static_cast<a::HdrDirection *>(malloc(layout.scratch_directions*sizeof(a::HdrDirection)));
    check(out&&scratch,"bounded storage");
    fill(source,true);
    memset(out,0xa5,layout.total_samples*sizeof(uint16_t));a::IblBakeResult result{};
    check(!a::ibl_bake(input,settings,out,layout.total_samples-1,scratch,layout.scratch_directions,&result)&&out[0]==0xa5a5&&
          !a::ibl_bake(input,settings,out,layout.total_samples,scratch,layout.scratch_directions-1,&result)&&out[0]==0xa5a5,"capacity failure untouched");
    check(!a::ibl_bake(input,settings,source,layout.total_samples,scratch,layout.scratch_directions,&result)&&!result.diffuse.samples,"source overlap rejected");
    alignas(a::IblBakeResult) uint8_t unaligned_result[sizeof(a::IblBakeResult)+1];
    memset(unaligned_result,0xa5,sizeof(unaligned_result));
    check(!a::ibl_bake(input,settings,out,layout.total_samples,scratch,layout.scratch_directions,
                       reinterpret_cast<a::IblBakeResult *>(unaligned_result+1)),"misaligned result rejected");
    for(const auto b:unaligned_result)check(b==0xa5,"misaligned result remains untouched");
    const size_t scratch_bytes=layout.scratch_directions*sizeof(a::HdrDirection);
    auto *unaligned_scratch=static_cast<uint8_t *>(malloc(scratch_bytes+1));
    check(unaligned_scratch!=nullptr,"malformed scratch backing storage");
    memset(unaligned_scratch,0xa5,scratch_bytes+1);
    check(!a::ibl_bake(input,settings,out,layout.total_samples,
                       reinterpret_cast<a::HdrDirection *>(unaligned_scratch+1),layout.scratch_directions,&result),
          "misaligned scratch rejected");
    for(size_t i=0;i<scratch_bytes+1;++i)check(unaligned_scratch[i]==0xa5,"misaligned scratch untouched");
    free(unaligned_scratch);
    check(!a::ibl_bake(input,settings,out,layout.total_samples,scratch,layout.scratch_directions,
                       reinterpret_cast<a::IblBakeResult *>(out)),"overlapping result rejected");
    for(size_t i=0;i<layout.total_samples;++i)check(out[i]==0xa5a5,"preflight failure output untouched");
    check(a::ibl_bake(input,settings,out,layout.total_samples,scratch,layout.scratch_directions,&result),"constant source bake");
    const uint16_t constant[]{0x4400,0x4000,0x3800};
    for(size_t i=0;i<result.diffuse.sample_count;++i)check(result.diffuse.samples[i]==constant[i%3],"constant irradiance exact");
    for(size_t i=0;i<result.radiance.sample_count;++i)check(result.radiance.samples[i]==constant[i%3],"constant radiance exact");
    check(a::hdr_image_data_valid(result.brdf),"actual LUT finite");
    double lut_max_error=0;
    const uint32_t xy[][2]{{2,3},{4,4},{7,5},{1,6},{6,7}};
    for(const auto &pair:xy){
        const auto x=pair[0],y=pair[1];const double nv=(double(x)+.5)/settings.brdf_width,rough=(double(y)+.5)/settings.brdf_height;
        for(uint32_t c=0;c<2;++c){
            const double expected=brdf_reference(nv,rough,c!=0);
            const double error=fabs(decode(result.brdf.samples[(y*settings.brdf_width+x)*2+c])-expected);
            lut_max_error=fmax(lut_max_error,error);
            check(error<.018,"independent BRDF integration");
        }
    }
    fill(source,false);
    a::HdrCubeSampler sampler{};check(a::hdr_cube_sampler_init(input,&sampler),"cube sampler");
    for(uint32_t f=0;f<6;++f)for(uint32_t y=0;y<source_side;++y)for(uint32_t x=0;x<source_side;++x){
        a::HdrDirection n{};float rgb[3]{};check(a::hdr_cube_texel_direction(f,source_side,x,y,&n)&&a::hdr_cube_sample(sampler,n,0,rgb),"native centre sample");
        for(uint32_t c=0;c<3;++c)check(fabsf(rgb[c]-decode(source[((size_t(f)*source_side+y)*source_side+x)*3+c]))<.00001f,"all faces centre orientation");
    }
    // Every cube edge approached from its two adjacent faces, with no
    // discontinuous clamped sampling at the seam in the smooth source.
    const double signs[]{-1,1};
    for(uint32_t first=0;first<3;++first)for(uint32_t second=first+1;second<3;++second)
        for(double sign_a:signs)for(double sign_b:signs){
            double va[3]{},vb[3]{};
            va[first]=sign_a*(1+1e-6);va[second]=sign_b;
            vb[first]=sign_a;vb[second]=sign_b*(1+1e-6);
            float pa[3]{},pb[3]{};
            check(a::hdr_cube_sample(sampler,{va[0],va[1],va[2]},0,pa)&&
                  a::hdr_cube_sample(sampler,{vb[0],vb[1],vb[2]},0,pb),"edge samples");
            for(uint32_t c=0;c<3;++c)check(fabsf(pa[c]-pb[c])<.003f,"all 12 edges continuous");
        }
    check(a::ibl_bake(input,settings,out,layout.total_samples,scratch,layout.scratch_directions,&result),"directional bake");
    check(!memcmp(source,result.radiance.samples,source_count*sizeof(uint16_t)),"mirror level exact original cube");
    double diffuse_max_error=0;
    for(uint32_t f=0;f<6;++f)for(uint32_t y=0;y<settings.diffuse_side;++y)for(uint32_t x=0;x<settings.diffuse_side;++x){
        a::HdrDirection n{};check(a::hdr_cube_texel_direction(f,settings.diffuse_side,x,y,&n),"diffuse direction");
        const double expected[]{1+n.x/3,1+n.y/3,1+n.z/3};
        for(uint32_t c=0;c<3;++c){
            const double error=fabs(decode(result.diffuse.samples[((size_t(f)*settings.diffuse_side+y)*settings.diffuse_side+x)*3+c])-expected[c]);
            diffuse_max_error=fmax(diffuse_max_error,error);check(error<.015,"cosine hemisphere analytical reference");
        }
    }
    // Independent one-dimensional quadrature for the GGX reflected
    // weighted mean of a linear directional field. Azimuth integrates
    // transverse directions to zero. The production Hammersley path is not
    // reused: integrate D(mu)*mu over half-vector cosine directly.
    a::HdrImageLevel levels[a::hdr_image_max_levels]{};size_t rad_count{};
    check(a::hdr_image_layout(result.radiance.shape,levels,a::hdr_image_max_levels,&rad_count),"radiance levels");
    double radiance_max_error=0,previous_coefficient=1;
    constexpr uint32_t quadrature=65536;
    for(uint32_t l=1;l<settings.radiance_levels;++l){
        const double rough=double(l)/(settings.radiance_levels-1),alpha=rough*rough,a2=alpha*alpha;
        const double low=sqrt(.5);double sum=0,weight=0;
        for(uint32_t k=0;k<quadrature;++k){
            const double mu=low+(1-low)*(double(k)+.5)/quadrature;
            const double nl=2*mu*mu-1,den=mu*mu*(a2-1)+1;
            const double w=(a2/(den*den))*mu*nl;
            weight+=w;sum+=w*nl;
        }
        const double coefficient=sum/weight;
        check(coefficient<previous_coefficient,"higher roughness reduces directional contrast");previous_coefficient=coefficient;
        const auto level=levels[l];
        for(uint32_t f=0;f<6;++f)for(uint32_t y=0;y<level.height;++y)for(uint32_t x=0;x<level.width;++x){
            a::HdrDirection n{};check(a::hdr_cube_texel_direction(f,level.width,x,y,&n),"radiance direction");
            const double wanted[]{1+.5*n.x*coefficient,1+.5*n.y*coefficient,1+.5*n.z*coefficient};
            const auto *actual=result.radiance.samples+level.offset+size_t(f)*level.face_samples+(size_t(y)*level.width+x)*3;
            for(uint32_t c=0;c<3;++c){
                const double error=fabs(decode(actual[c])-wanted[c]);
                radiance_max_error=fmax(radiance_max_error,error);check(error<.015,"independent GGX prefilter reference");
            }
        }
    }
    printf("IBL offline bake work %llu output %zu bytes scratch %zu bytes; constant exact, directional diffuse max %.5f, GGX radiance max %.5f, independent BRDF max %.5f\n",
           (unsigned long long)layout.evaluations,layout.total_samples*sizeof(uint16_t),layout.scratch_directions*sizeof(a::HdrDirection),
           diffuse_max_error,radiance_max_error,lut_max_error);
    free(scratch);free(out);free(source);
}
