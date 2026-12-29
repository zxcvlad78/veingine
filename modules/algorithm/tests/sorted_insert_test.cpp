#include "veingine/algorithm/sorted_insert.hpp"
#include <stdio.h>
#include <stdlib.h>

int main(){
    uint32_t values[8]{},count=0;
    constexpr uint32_t input[]{UINT32_MAX,3,0,3,9,1,UINT32_MAX,2};
    constexpr uint32_t expected[]{0,1,2,3,3,9,UINT32_MAX,UINT32_MAX};
    for(uint32_t value:input){
        veingine::algorithm::insert_sorted_u32(values,count++,value);
        for(uint32_t i=1;i<count;++i)
            if(values[i-1]>values[i])return EXIT_FAILURE;
    }
    for(uint32_t i=0;i<count;++i)if(values[i]!=expected[i])return EXIT_FAILURE;
    // In-place projection is allowed to supply a value from the same
    // buffer; the unprocessed suffix stays untouched.
    uint32_t projection[]{9,8,7,6,5};
    for(uint32_t i=0;i<5;++i){
        veingine::algorithm::insert_sorted_u32(projection,i,projection[i]);
        for(uint32_t j=i+1;j<5;++j)if(projection[j]!=9-j)return EXIT_FAILURE;
    }
    for(uint32_t i=0;i<5;++i)if(projection[i]!=5+i)return EXIT_FAILURE;
    puts("Bounded ordinal sorted insertion PASS");
}
