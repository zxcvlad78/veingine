#include "content/mobility.hpp"
#include <math.h>
namespace veingine::examples::veinbash {
bool locomotion_curve_valid(const LocomotionPoint *p,uint32_t n){
    if(!n)return !p;
    if(!p||n<2||p[0].load!=0||p[0].speed!=1||p[n-1].load!=1)return false;
    for(uint32_t i=0;i<n;++i){
        if(!isfinite(p[i].load)||!isfinite(p[i].speed)||p[i].load<0||p[i].load>1||p[i].speed<0||p[i].speed>1||
           (i&&(p[i].load<=p[i-1].load||p[i].speed>p[i-1].speed)))return false;
    }
    return true;
}
}
