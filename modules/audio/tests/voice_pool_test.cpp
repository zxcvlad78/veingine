#include "veingine/audio/mixer.hpp"
#include "veingine/audio/spatial.hpp"
#include "../src/voice_slots.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace {
using namespace veingine::audio;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"voice pool:%d %s\n",__LINE__,#x);exit(1);} } while(0)
uint64_t clock_ns(){timespec t{};CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
void hash(uint64_t &h,const void *p,size_t n){auto *b=static_cast<const uint8_t *>(p);while(n--){h^=*b++;h*=UINT64_C(1099511628211);}}
uint32_t random(uint32_t &seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
const float pcm[]{.01f,-.2f,.15f,.08f,-.03f,.06f,.04f,-.01f,.025f,.03f};
const float mono[]{.05f,-.06f,.04f};
struct Fixture {AudioMixer *m;AudioClipId loop,once;AudioVoiceId *voices;uint32_t capacity;};
Fixture create(uint32_t count){
    Fixture f{audio_create({48000,2,count,64,1024,3,7}),{},{},nullptr,count};
    CHECK(f.m);f.voices=static_cast<AudioVoiceId *>(calloc(count,sizeof(AudioVoiceId)));CHECK(f.voices);
    f.loop=audio_load_pcm(f.m,pcm,5,2,44100);
    f.once=audio_load_pcm(f.m,mono,3,1,32000);
    CHECK(f.loop.generation&&f.once.generation&&audio_set_bus_peak_budget(f.m,1,.6f,.2f));
    return f;
}
void destroy(Fixture &f){audio_destroy(f.m);free(f.voices);}
AudioVoiceId play(Fixture &f,uint32_t which,bool loop){
    const AudioSpatial pos{{float(which%16),float(which%5),float(which%9)},1.f,12.f};
    const AudioPlay options{float(which%10+1)*.06f,float(int(which%9)-4)*.1f,loop};
    return audio_play_spatial(f.m,loop?f.loop:f.once,options,which%3,pos);
}
void mix_digest(Fixture &f,uint64_t &digest,size_t frames){
    float out[128]{};CHECK(frames<=64&&audio_mix(f.m,out,frames));
    hash(digest,out,frames*2*sizeof(float));
    AudioMixStats stats{};CHECK(audio_mix_stats(f.m,&stats));
    hash(digest,&stats.mixed_frames,sizeof(stats.mixed_frames));hash(digest,&stats.clipped_samples,sizeof(stats.clipped_samples));hash(digest,&stats.preclip_peak,sizeof(stats.preclip_peak));
    for(uint32_t bus=0;bus<3;++bus){
        AudioBusMixStats b{};CHECK(audio_bus_mix_stats(f.m,bus,&b));hash(digest,&b.predicted_peak,sizeof(b.predicted_peak));hash(digest,&b.scale,sizeof(b.scale));hash(digest,&b.voices,sizeof(b.voices));
    }
}
void retired_slots(){
    detail::VoiceSlots slots{};CHECK(detail::voice_slots_create(slots,65));
    for(uint32_t i=0;i<65;++i)CHECK(detail::voice_slot_acquire(slots)==i);
    CHECK(detail::voice_slot_acquire(slots)==UINT32_MAX);
    // Exact bitset boundary and retired generation: no out-of-range tail
    // slot and never reuse a slot whose generation wrapped to zero.
    detail::voice_slot_release(slots,63,false);
    detail::voice_slot_release(slots,64,true);
    detail::voice_slot_release(slots,1,true);
    CHECK(detail::voice_slot_acquire(slots)==1);
    CHECK(detail::voice_slot_acquire(slots)==64);
    CHECK(detail::voice_slot_acquire(slots)==UINT32_MAX);
    uint32_t expected=0;
    detail::visit_voices(slots,[&](uint32_t i){if(expected==63)++expected;CHECK(i==expected++);});
    CHECK(expected==65&&!detail::voice_slot_active(slots,63));
    free(slots.active);
}
void contract(uint32_t capacity){
    auto f=create(capacity);
    for(uint32_t i=0;i<capacity;++i){auto v=play(f,i,true);CHECK(v.generation&&v.slot==i);f.voices[i]=v;}
    CHECK(!play(f,0,true).generation);
    for(uint32_t i=0;i<capacity;i+=3){CHECK(audio_stop(f.m,f.voices[i])&&!audio_is_playing(f.m,f.voices[i]));}
    for(uint32_t i=0;i<capacity;i+=3){auto v=play(f,i,false);CHECK(v.generation&&v.slot==i&&v.generation==f.voices[i].generation+1);f.voices[i]=v;}
    uint64_t digest=UINT64_C(14695981039346656037);mix_digest(f,digest,64);
    for(uint32_t i=0;i<capacity;++i)CHECK(audio_is_playing(f.m,f.voices[i])==(i%3!=0));
    // All natural completion holes reuse the exact same ascending slot.
    for(uint32_t i=0;i<capacity;i+=3){auto v=play(f,i,true);CHECK(v.generation&&v.slot==i);f.voices[i]=v;}
    uint32_t seed=1234567;
    for(uint32_t k=0;k<200;++k){
        uint32_t i=random(seed)%capacity;
        auto stale=f.voices[i];
        if(audio_is_playing(f.m,stale)){CHECK(audio_stop(f.m,stale));}
        uint32_t expected=0;
        while(expected<capacity&&audio_is_playing(f.m,f.voices[expected]))++expected;
        const auto v=play(f,random(seed),k%3!=0);
        CHECK(v.generation&&expected<capacity&&v.slot==expected);
        f.voices[expected]=v;
        CHECK(!audio_is_playing(f.m,stale));
        CHECK(audio_set_listener(f.m,{{float(k%16),3,2},{1,0,1}}));
        CHECK(audio_set_bus_gain(f.m,k%3,float(k%7)*.15f));
        CHECK(audio_set_master_gain(f.m,float(k%5)*.24f));
        mix_digest(f,digest,k%64+1);
    }
    CHECK(audio_unload(f.m,f.loop)&&audio_unload(f.m,f.once));
    for(uint32_t i=0;i<capacity;++i)CHECK(!audio_is_playing(f.m,f.voices[i]));
    float silence[4]{1,1,1,1};CHECK(audio_mix(f.m,silence,2));
    for(float sample:silence)CHECK(sample==0);
    printf("contract capacity %u digest %016llx\n",capacity,static_cast<unsigned long long>(digest));destroy(f);
}
void benchmark(uint32_t capacity,uint32_t active,uint32_t blocks){
    auto f=create(capacity);
    const auto start=clock_ns();
    for(uint32_t i=0;i<active;++i){f.voices[i]=play(f,i,true);CHECK(f.voices[i].generation&&f.voices[i].slot==i);}
    const auto inserted=clock_ns();
    uint64_t digest=UINT64_C(14695981039346656037);
    uint64_t listener=0,mix=0;float out[128];
    for(uint32_t k=0;k<blocks;++k){
        auto t=clock_ns();CHECK(audio_set_listener(f.m,{{float(k%32),3,2},{1,0,1}}));auto u=clock_ns();
        CHECK(audio_mix(f.m,out,32));auto v=clock_ns();
        listener+=u-t;mix+=v-u;hash(digest,out,64*sizeof(float));
    }
    CHECK(audio_unload(f.m,f.loop));
    for(uint32_t i=0;i<active;++i)CHECK(!audio_is_playing(f.m,f.voices[i]));
    printf("bench %u/%u insert %.3f ms listener %.3f us mix %.3f us digest %016llx\n",active,capacity,
           double(inserted-start)/1e6,double(listener)/blocks/1e3,double(mix)/blocks/1e3,static_cast<unsigned long long>(digest));
    destroy(f);
}
}
int main(int argc,char **argv){
    retired_slots();
    const uint32_t sizes[]{1,63,64,65,129,1025}; for(uint32_t size:sizes)contract(size);
    if(argc==2&&!strcmp(argv[1],"--bench")){
        for(uint32_t round=0;round<3;++round){
            benchmark(128,128,100);benchmark(512,512,100);benchmark(2048,2048,100);
            benchmark(10000,10000,20);benchmark(100000,128,100);benchmark(100000,0,100);
        }
    }
}
