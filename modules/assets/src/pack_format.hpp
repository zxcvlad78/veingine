#pragma once
#include "veingine/assets/pack.hpp"
#include "veingine/assets/file_metadata.hpp"
#include "veingine/assets/binary.hpp"
#include "path_internal.hpp"
#include <string.h>
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#include <nmmintrin.h>
#endif

namespace veingine::assets::detail::pack_format {
inline constexpr size_t header_size=40, record_size=24;
inline constexpr uint8_t magic[8]={'V','N','G','P','C','K',0,1};
inline uint64_t u64(const uint8_t *p){return uint64_t(read_u32_le(p))|(uint64_t(read_u32_le(p+4))<<32);}
inline void put64(uint8_t *p,uint64_t v){write_u32_le(p,uint32_t(v));write_u32_le(p+4,uint32_t(v>>32));}
// CRC32C (Castagnoli); 1 KiB constant table avoids eight branches per byte.
struct CrcTable {uint32_t words[256];};
inline constexpr CrcTable make_crc_table(){
    CrcTable table{};
    for(uint32_t n=0;n<256;++n){
        uint32_t c=n;
        for(unsigned i=0;i<8;++i)c=(c>>1)^(UINT32_C(0x82f63b78)&uint32_t(0-(c&1)));
        table.words[n]=c;
    }
    return table;
}
inline constexpr auto crc_table=make_crc_table();
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
__attribute__((target("sse4.2"))) inline uint32_t crc_hardware(uint32_t c,const uint8_t *p,size_t n){
    uint64_t state=c;
    while(n>=sizeof(uint64_t)){
        uint64_t word;memcpy(&word,p,sizeof(word));
        state=_mm_crc32_u64(state,word);p+=sizeof(word);n-=sizeof(word);
    }
    c=uint32_t(state);
    while(n--)c=_mm_crc32_u8(c,*p++);
    return c;
}
#endif
inline uint32_t crc_update(uint32_t c,const uint8_t *p,size_t n){
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    // CRC32C instruction is optional on x86-64; retain the exact portable path
    // for other CPUs without raising the module's ISA baseline.
    if(__builtin_cpu_supports("sse4.2"))return crc_hardware(c,p,n);
#endif
    while(n--)c=(c>>8)^crc_table.words[(c^*p++)&255u];
    return c;
}
inline uint32_t crc(const void *p,size_t n){return ~crc_update(UINT32_MAX,static_cast<const uint8_t *>(p),n);}
inline bool limits_valid(const PackLimits &l){
    return l.max_entries&&l.max_table_bytes>=record_size+2&&l.max_path_bytes>=2&&l.max_file_bytes&&
           l.max_package_bytes>=header_size&&l.max_package_bytes<=uint64_t(INT64_MAX);
}
inline bool snapshot(FileNativeHandle fd,const FileMetadata &saved){FileMetadata now{};return file_observe(fd, now)==0&&file_same_snapshot(saved,now);}
inline bool canonical(const char *key,size_t size,char *scratch,size_t cap){
    // Strict wire paths, unlike AssetServer caller aliases, cannot contain
    // redundant components. A terminator must be inside the validated span.
    if(!key||!size||size>=cap||memchr(key,0,size)||key[size]!=0)return false;
    size_t written{};
    if(!normalize_path(key,scratch,cap,&written)||written!=size||memcmp(key,scratch,size))return false;
    for(size_t i=0;i<size;++i){const auto c=uint8_t(key[i]);if(c<0x20||c==0x7f)return false;}
    return valid_path_utf8(key,size);
}
}
