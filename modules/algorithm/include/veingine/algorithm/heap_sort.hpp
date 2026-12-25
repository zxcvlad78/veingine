#pragma once
#include <stdint.h>

namespace veingine::algorithm {
// Ascending in-place unstable sort of assignable records under a strict weak
// ordering. Count zero accepts a null array. No allocation or recursion;
// O(n) when already ordered, O(n log n) otherwise. Equivalent records have no
// promised order: callers needing reproducibility across input permutations
// must supply a total key.
// Returns true if an unordered input was permuted, false if already ordered.
template <typename T,typename Less>
inline bool heap_sort(T *a,uint32_t count,Less less){
    bool sorted=true;
    for(uint32_t i=1;i<count;++i)if(less(a[i],a[i-1])){sorted=false;break;}
    if(sorted)return false;
    auto sift=[&](uint32_t root,uint32_t size){
        while(root<size/2){
            uint32_t child=root*2+1;
            if(child+1<size&&less(a[child],a[child+1]))++child;
            if(!less(a[root],a[child]))return;
            const T t=a[root];a[root]=a[child];a[child]=t;root=child;
        }
    };
    for(uint32_t i=count/2;i>0;--i)sift(i-1,count);
    for(uint32_t i=count;i>1;--i){
        const T t=a[0];a[0]=a[i-1];a[i-1]=t;sift(0,i-1);
    }
    return true;
}
} // namespace veingine::algorithm
