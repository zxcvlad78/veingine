#pragma once
#include "veingine/algorithm/heap_sort.hpp"

namespace veingine::algorithm {
namespace detail {
template<typename T> inline void group_swap(T &a,T &b){
    if(&a!=&b){const T temp=a;a=b;b=temp;}
}
template<typename T,typename Compare>
void group_partition(T *items,uint32_t count,uint32_t depth,Compare compare){
    while(count>1){
        if(!depth){
            heap_sort(items,count,[&](const T &a,const T &b){return compare(a,b)<0;});
            return;
        }
        --depth;
        // Median of three avoids the usual monotone-input worst case.
        const T *a=items,*b=items+count/2,*c=items+count-1;
        if(compare(*a,*b)>0){const T *temp=a;a=b;b=temp;}
        if(compare(*b,*c)>0){const T *temp=b;b=c;c=temp;}
        if(compare(*a,*b)>0)b=a;
        const T pivot=*b;
        // Three-way partition. Equivalent records are excluded from all
        // subsequent work, unlike a heap per instance of a repeated draw key.
        uint32_t first=0,i=0,last=count;
        while(i<last){
            const auto order=compare(items[i],pivot);
            if(order<0){group_swap(items[first++],items[i++]);}
            else if(order>0){group_swap(items[i],items[--last]);}
            else ++i;
        }
        // Recursion on the smaller side only; the larger side is a loop.
        if(first<count-last){
            group_partition(items,first,depth,compare);
            items+=last;count-=last;
        }else{
            group_partition(items+last,count-last,depth,compare);
            count=first;
        }
    }
}
} // namespace detail

// Ascending in-place unstable sort with a three-way comparator (<0,0,>0).
// Intended for repeated grouping keys, including opaque render batches.
// Preserves already ordered input, no heap allocations; O(n log n) worst
// case via introspective heap fallback and O(log n) stack records.
template<typename T,typename Compare>
bool group_sort(T *items,uint32_t count,Compare compare){
    bool sorted=true;
    for(uint32_t i=1;i<count;++i)if(compare(items[i],items[i-1])<0){sorted=false;break;}
    if(sorted)return false;
    uint32_t depth=0;
    for(uint32_t n=count;n>1;n>>=1)depth+=2;
    detail::group_partition(items,count,depth,compare);
    return true;
}
} // namespace veingine::algorithm
