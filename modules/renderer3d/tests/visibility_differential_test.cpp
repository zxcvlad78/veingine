#include "veingine/renderer3d/visibility.hpp"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace r=veingine::renderer3d;
namespace {
void require(bool ok,const char *label,uint32_t trial){
    if(!ok){fprintf(stderr,"frustum differential: %s trial=%u\n",label,trial);exit(1);}
}
uint32_t next(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
float sample(uint32_t &seed,bool extreme){
    const uint32_t bits=next(seed);
    if(extreme){
        // Binary32 bit patterns including subnormal and almost-FLT_MAX.
        // Reduce all-ones exponent to the largest finite exponent.
        uint32_t finite_bits=bits;
        if((finite_bits&UINT32_C(0x7f800000))==UINT32_C(0x7f800000))finite_bits^=UINT32_C(0x00800000);
        float value;static_assert(sizeof(value)==sizeof(finite_bits));
        memcpy(&value,&finite_bits,sizeof(value));return value;
    }
    return float(int32_t(bits%2049)-1024)/128.f;
}
// The old generic transformed-plane contract, retained solely as a
// differential reference, including its conservative rejection margin.
bool previous(const r::Frustum &f,const r::Bounds3D &b,const float *m){
    for(const auto &p:f.planes){
        double local[4]{};
        for(unsigned j=0;j<4;++j)
            local[j]=m?p[0]*m[j*4]+p[1]*m[j*4+1]+p[2]*m[j*4+2]+p[3]*m[j*4+3]:p[j];
        double d=local[3];
        for(unsigned j=0;j<3;++j)d+=local[j]*(local[j]>=0?b.max[j]:b.min[j]);
        if(d<0){
            double magnitude=0;
            for(unsigned j=0;j<4;++j){
                double terms=fabs(p[j]);
                if(m){terms=0;for(unsigned k=0;k<4;++k)terms+=fabs(p[k]*m[j*4+k]);}
                magnitude+=terms*(j<3?fmax(fabs(b.min[j]),fabs(b.max[j])):1);
            }
            if(d < -16*DBL_EPSILON*magnitude)return false;
        }
    }
    return true;
}
// Independent world-space eight-corner oracle. It does NOT transform
// the plane or choose a support corner. Long double and an explicit
// forward-error bound make uncertain near-cancellation cases inconclusive.
bool proved_visible(const r::Frustum &f,const r::Bounds3D &b,const float *m){
    for(const auto &plane:f.planes){
        bool plane_has_corner=false;
        for(unsigned corner=0;corner<8;++corner){
            const long double v[]{corner&1?b.max[0]:b.min[0],corner&2?b.max[1]:b.min[1],
                                  corner&4?b.max[2]:b.min[2],1};
            long double world[4]{},row_magnitude[4]{};
            for(unsigned row=0;row<4;++row){
                if(m){
                    for(unsigned col=0;col<4;++col){
                        const long double product=static_cast<long double>(m[col*4+row])*v[col];
                        world[row]+=product;row_magnitude[row]+=fabsl(product);
                    }
                }else{world[row]=v[row];row_magnitude[row]=fabsl(v[row]);}
            }
            long double sum=0,magnitude=0;
            for(unsigned k=0;k<4;++k){
                sum+=static_cast<long double>(plane[k])*world[k];
                magnitude+=fabsl(static_cast<long double>(plane[k]))*row_magnitude[k];
            }
            // Conservative for four products per coordinate plus dot product.
            if(sum>=64*LDBL_EPSILON*magnitude){plane_has_corner=true;break;}
        }
        if(!plane_has_corner)return false;
    }
    return true;
}
void verify(const r::Frustum &f,const r::Bounds3D &b,const float *m,uint32_t trial,uint32_t &accepted,uint32_t &proved){
    const bool answer=r::frustum_visible(f,b,m),ref=previous(f,b,m);
    require(answer==ref,"prior conservative decision mismatch",trial);
    const bool inside=proved_visible(f,b,m);
    require(answer||!inside,"world-corner oracle proved possible visibility",trial);
    accepted+=answer;proved+=inside;
}
}
int main(){
    constexpr uint32_t cases=30000;
    uint32_t seed=0x6dd513abu,accepted=0,proved=0;
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float perspective[]{1,0,0,0,0,1,0,0,0,0,-11.f/9,-1,0,0,-20.f/9,0};
    r::Frustum identity_frustum{},perspective_frustum{};
    require(r::frustum_create(&identity_frustum,identity)&&r::frustum_create(&perspective_frustum,perspective),"fixtures",0);
    for(uint32_t trial=0;trial<cases*4;++trial){
        const unsigned mode=trial/cases;
        const bool extreme=(trial%3)==0;
        r::Bounds3D b{};
        for(unsigned j=0;j<3;++j){
            const float a=sample(seed,extreme),c=sample(seed,extreme);
            b.min[j]=a<c?a:c;b.max[j]=a<c?c:a;
        }
        float m[16]{};
        if(mode==1){
            m[0]=sample(seed,extreme);m[5]=sample(seed,extreme);m[10]=sample(seed,extreme);
        }else if(mode>=2){
            for(unsigned col=0;col<3;++col)for(unsigned row=0;row<3;++row)m[col*4+row]=sample(seed,extreme);
        }
        for(unsigned row=0;row<3;++row)m[12+row]=sample(seed,extreme);
        m[15]=1;
        if(mode==3)for(unsigned col=0;col<4;++col)m[col*4+3]=sample(seed,extreme);
        r::Frustum random{};
        float vp[16];
        for(float &v:vp)v=sample(seed,extreme);
        require(r::frustum_create(&random,vp),"finite matrix",trial);
        const auto &f=trial%3==0?identity_frustum:trial%3==1?perspective_frustum:random;
        verify(f,b,mode?m:nullptr,trial,accepted,proved);
    }
    // Boundary cases include negative diagonal scale and enormous cancellation
    // of scale/translation. Nextafter samples both sides of the plane.
    const r::Bounds3D box{{-1,-1,-1},{1,1,1}};
    for(uint32_t i=0;i<cases;++i){
        const float scale=ldexpf(.5f+float(next(seed)%1024)/1024.f,int(next(seed)%275)-148);
        float m[]{scale,0,0,0,0,1,0,0,0,0,1,0,1+scale,0,0,1};
        if(i&1)m[0]=-scale;
        if(i%3==1)m[12]=nextafterf(m[12],INFINITY);
        if(i%3==2)m[12]=nextafterf(m[12],-INFINITY);
        // Add real shear half the time, with its corresponding extent.
        if(i%2==0){m[4]=scale;m[12]=1+2*scale;
            if(i%3==1)m[12]=nextafterf(m[12],INFINITY);
            if(i%3==2)m[12]=nextafterf(m[12],-INFINITY);
        }
        verify(identity_frustum,box,m,cases*4+i,accepted,proved);
    }
    for(unsigned j=0;j<3;++j)for(unsigned end=0;end<2;++end){
        auto malformed=box;
        (end?malformed.max:malformed.min)[j]=NAN;
        const float translated[]{1,0,0,0,0,1,0,0,0,0,1,0,4,0,0,1};
        require(r::frustum_visible(identity_frustum,malformed,translated)==
                previous(identity_frustum,malformed,translated),"single-NaN extent legacy semantics",cases*5);
    }
    require(accepted>0&&accepted<cases*5&&proved>0,"both visible and culled paths",cases*5);
    printf("Frustum exact previous compatibility and independent world-corner oracle: %u trials, %u accepted, %u proved visible PASS\n",
           cases*5,accepted,proved);
}
