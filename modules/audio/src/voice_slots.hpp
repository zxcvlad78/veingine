#pragma once
#include "veingine/algorithm/bit.hpp"
#include <stdlib.h>

namespace veingine::audio {
namespace detail {
inline constexpr uint32_t voice_word_bits=sizeof(uint64_t)*8;
struct VoiceSlots {
    uint64_t *active,*free;
    uint32_t words,first_free;
};
inline bool voice_slots_create(VoiceSlots &s,uint32_t count){
    s.words=count/voice_word_bits+uint32_t(count%voice_word_bits!=0);
    s.active=static_cast<uint64_t *>(calloc(s.words,2*sizeof(uint64_t)));
    if(!s.active)return false;
    s.free=s.active+s.words;
    for(uint32_t i=0;i<s.words;++i)s.free[i]=UINT64_MAX;
    if(count%voice_word_bits)s.free[s.words-1]=(uint64_t(1)<<(count%voice_word_bits))-1;
    return true;
}
inline uint64_t slot_bit(uint32_t index){return uint64_t(1)<<(index%voice_word_bits);}
inline bool voice_slot_active(const VoiceSlots &s,uint32_t index){
    return (s.active[index/voice_word_bits]&slot_bit(index))!=0;
}
// Lowest reusable slot, exactly as the previous ascending table scan.
// The first-free word only advances over exhausted words; freeing a lower
// slot moves it back. Retired slots never re-enter the free mask.
inline uint32_t voice_slot_acquire(VoiceSlots &s){
    while(s.first_free<s.words&&!s.free[s.first_free])++s.first_free;
    if(s.first_free==s.words)return UINT32_MAX;
    auto &bits=s.free[s.first_free];
    const uint32_t bit=algorithm::first_bit64(bits);
    const uint64_t mask=uint64_t(1)<<bit;
    bits&=~mask;s.active[s.first_free]|=mask;
    return s.first_free*voice_word_bits+bit;
}
inline void voice_slot_release(VoiceSlots &s,uint32_t index,bool reusable){
    const uint32_t word=index/voice_word_bits;const auto mask=slot_bit(index);
    s.active[word]&=~mask;
    if(reusable){s.free[word]|=mask;if(word<s.first_free)s.first_free=word;}
}
// Snapshot one word at a time; traversal may remove its current slot, but
// never inserts another voice. Exact ascending slot order preserves FP sums.
// Full words traverse contiguously, avoiding a bit scan per dense voice.
template<typename F> inline void visit_voices(const VoiceSlots &s,F visit){
    for(uint32_t word=0;word<s.words;++word){
        uint64_t bits=s.active[word];
        const uint32_t base=word*voice_word_bits;
        if(bits==UINT64_MAX){
            for(uint32_t bit=0;bit<voice_word_bits;++bit)visit(base+bit);
        }else while(bits){
            visit(base+algorithm::first_bit64(bits));
            bits&=bits-1;
        }
    }
}
}
}
