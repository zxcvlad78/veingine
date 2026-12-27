#pragma once
#include "veingine/ecsdb/database.hpp"
namespace veingine::ecsdb {
using Entry=schema::RegistryEntry;
inline void wire_put(uint8_t *p,uint64_t v,size_t n){for(size_t i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
inline uint64_t wire_get(const uint8_t *p,size_t n){uint64_t v=0;for(size_t i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
struct Draft { const Database *db; uint8_t *bytes; uint64_t *present; ecs::EcsComponent *components; const void **initials; uint32_t component_capacity, presence_words; };
// One canonical presence bitmap, not a second list of component IDs.
inline constexpr uint32_t presence_bits=sizeof(uint64_t)*8;
inline uint32_t presence_word_count(uint32_t count){
    return count/presence_bits+uint32_t(count%presence_bits!=0);
}
inline bool draft_present(const Draft *a,uint32_t index){
    return (a->present[index/presence_bits]&(uint64_t(1)<<(index%presence_bits)))!=0;
}
inline void draft_mark_present(Draft *a,uint32_t index){
    a->present[index/presence_bits]|=uint64_t(1)<<(index%presence_bits);
}
// Nonzero input. GCC/Clang use the native bit index; other compilers use
// the same six narrowing steps without a platform-specific dependency.
inline uint32_t first_bit(uint64_t value){
#if defined(__GNUC__) || defined(__clang__)
    return uint32_t(__builtin_ctzll(value));
#else
    uint32_t index=0;
    for(uint32_t half=presence_bits/2;half;half/=2){
        const uint64_t mask=(uint64_t(1)<<half)-1;
        if(!(value&mask)){index+=half;value>>=half;}
    }
    return index;
#endif
}
struct PresenceCursor { const Draft *draft; uint32_t word; uint64_t bits; };
inline uint32_t next_present(PresenceCursor &cursor){
    while(!cursor.bits){
        if(cursor.word==cursor.draft->presence_words)return UINT32_MAX;
        cursor.bits=cursor.draft->present[cursor.word++];
    }
    const uint32_t index=(cursor.word-1)*presence_bits+first_bit(cursor.bits);
    cursor.bits&=cursor.bits-1;
    return index;
}
enum class EncodeStatus : uint8_t {ok,invalid,limit};
EncodeStatus entity_encode_status(const Database *,ecs::EcsEntity,void *,size_t,size_t *);
EncodeStatus draft_encode_status(const Draft *,void *,size_t,size_t *);
const Entry *find_entry(const Database *,const char *);
bool draft_add_entry(Draft *,const Entry *);
const schema::Property *find_property(const schema::Schema &,const char *key);
void diagnose(DraftDiagnostic *,DraftError,const char *component=nullptr,const char *field=nullptr,
              ecs::EcsStatus=ecs::ECS_INVALID);
} // namespace veingine::ecsdb
