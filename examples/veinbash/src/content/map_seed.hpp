#pragma once
#include <stdint.h>
namespace veingine::examples::veinbash {
// One canonical decimal parser for command line and retained seed field.
// The bound is the generator's binary uint32 seed width, not gameplay data.
inline constexpr uint32_t map_generation_version=1; // dry format, kept byte-for-byte
inline constexpr uint32_t map_generation_wet_version=2;
inline constexpr uint32_t map_generation_natural_version=3;
inline constexpr uint32_t map_generation_cluster_version=4;
inline constexpr uint32_t map_generation_biome_version=5;
inline constexpr bool map_generation_supported(uint32_t version){return version>=map_generation_version&&version<=map_generation_biome_version;}
inline constexpr bool map_generation_natural(uint32_t version){return version>=map_generation_natural_version&&map_generation_supported(version);}
inline bool parse_map_seed(const char *text,uint32_t *out){
    if(!text||!*text||!out)return false;
    uint32_t value=0;
    for(const char *p=text;*p;++p){
        if(*p<'0'||*p>'9')return false;
        const uint32_t digit=uint32_t(*p-'0');
        if(value>(UINT32_MAX-digit)/10)return false;
        value=value*10+digit;
    }
    *out=value;return true;
}
}
