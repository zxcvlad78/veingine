#pragma once
#include <stddef.h>
#include <float.h>
#include <math.h>

namespace veingine::algorithm {
namespace detail {
// Grow a nonoverlapping expansion using error-free TwoSum. A product
// of two binary32 values is exact in binary64; a third factor may round.
inline unsigned determinant_expansion_add(double *expansion,unsigned count,double value){
    unsigned written=0;
    for(unsigned i=0;i<count;++i){
        const double x=expansion[i],sum=value+x;
        const double b=sum-value;
        const double error=(value-(sum-b))+(x-b);
        if(error!=0)expansion[written++]=error;
        value=sum;
    }
    if(value!=0||!written)expansion[written++]=value;
    return written;
}
template<size_t Stride,size_t Extent>
inline bool exact_determinant3_nonzero(const float (&v)[Extent]){
    // Six triple products; each contributes at most two terms. FMA
    // recovers the rounding residual; all binary32 triples fit binary64.
    constexpr size_t s=Stride,t=2*Stride;
    constexpr size_t triples[][3]{{0,s+1,t+2},{0,s+2,t+1},{s,1,t+2},
                                  {s,2,t+1},{t,1,s+2},{t,2,s+1}};
    double expansion[12]{};unsigned count=0;
    for(unsigned i=0;i<6;++i){
        const auto *indices=triples[i];
        const double ab=double(v[indices[0]])*v[indices[1]];
        const double high=ab*v[indices[2]],low=fma(ab,double(v[indices[2]]),-high);
        const double sign=(i==1||i==2||i==5)?-1.:1.;
        count=determinant_expansion_add(expansion,count,low*sign);
        count=determinant_expansion_add(expansion,count,high*sign);
    }
    return count&&expansion[count-1]!=0;
}
} // namespace detail

// Exact nonzero test for the linear 3x3 of a finite binary32 matrix.
// Caller already validates the nine finite elements. Stride is measured
// in floats; row- and column-major layouts have the same determinant.
// No allocation, no tolerance on near-singular but nonzero determinants.
template<size_t Stride,size_t Extent>
inline bool determinant3_nonzero_finite(const float (&v)[Extent]){
    static_assert(Stride>=3&&Extent>=3&&Stride<=(Extent-3)/2);
    constexpr size_t s=Stride,t=2*Stride;
    if(v[1]==0&&v[2]==0&&v[s]==0&&v[s+2]==0&&v[t]==0&&v[t+1]==0)
        return v[0]!=0&&v[s+1]!=0&&v[t+2]!=0;
    const double a=double(v[s+1])*v[t+2],b=double(v[s+2])*v[t+1];
    const double c=double(v[1])*v[t+2],d=double(v[2])*v[t+1];
    const double e=double(v[1])*v[s+2],f=double(v[2])*v[s+1];
    const double det=double(v[0])*(a-b)-double(v[s])*(c-d)+double(v[t])*(e-f);
    const double permanent=fabs(v[0])*(fabs(a)+fabs(b))+fabs(v[s])*(fabs(c)+fabs(d))+
        fabs(v[t])*(fabs(e)+fabs(f));
    // Conservative bound exceeding the accumulated roundoff of this
    // fixed three-product expression; near cancellation use the exact test.
    if(fabs(det)>16.*DBL_EPSILON*permanent)return true;
    return permanent!=0&&detail::exact_determinant3_nonzero<Stride>(v);
}
} // namespace veingine::algorithm
