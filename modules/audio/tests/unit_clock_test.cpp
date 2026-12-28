#include "veingine/audio/clip.hpp"
#include "veingine/audio/mixer.hpp"
#include "veingine/audio/spatial.hpp"
#include "veingine/audio/voice.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace a=veingine::audio;
namespace {
void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Audio unit clock: %s\n",label);exit(1);}}
#define CHECK(x) check(bool(x),#x)
constexpr uint32_t rate=48000;
constexpr float stereo[]{.125f,-.5f,-.25f,.75f,.5f,-.375f,-.0f,.0f,.375f,-.125f,-.75f,.25f,.625f,-.625f};
constexpr uint32_t clip_frames=sizeof(stereo)/(2*sizeof(float));
void expected(const float *out,size_t frames,uint32_t cursor,bool loop,bool point){
    for(size_t i=0;i<frames;++i){
        float left=0,right=0;
        if(loop||cursor<clip_frames){
            const auto idx=(loop?cursor%clip_frames:cursor)*2;
            left=stereo[idx];right=stereo[idx+1];if(point)left=right=(left+right)*.5f;
        }
        CHECK(out[2*i]==left&&out[2*i+1]==right);++cursor;
    }
}
void unit_loop(bool point){
    auto *m=a::audio_create({rate,1,1,64,sizeof(stereo)});CHECK(m);
    const auto clip=a::audio_load_pcm(m,stereo,clip_frames,2,rate);CHECK(clip.generation);
    const auto voice=point?a::audio_play_spatial(m,clip,{1,0,true},0,{{0,0,0},1,2}):a::audio_play(m,clip,{1,0,true});
    CHECK(voice.generation);
    float out[32]{};
    CHECK(a::audio_mix(m,out,16));expected(out,16,0,true,point);
    CHECK(a::audio_set_master_gain(m,0));
    // Large non-multiple loop advance, including multi-block clock wrap.
    constexpr size_t frames=65537;
    auto *silent=static_cast<float*>(malloc(frames*2*sizeof(float)));CHECK(silent);
    CHECK(a::audio_mix(m,silent,frames)&&a::audio_is_playing(m,voice));
    for(size_t i=0;i<frames*2;++i)CHECK(silent[i]==0.f);
    free(silent);
    CHECK(a::audio_set_master_gain(m,1)&&a::audio_mix(m,out,16));
    expected(out,16,uint32_t((frames+16)%clip_frames),true,point);
    CHECK(a::audio_stop(m,voice)&&a::audio_unload(m,clip));a::audio_destroy(m);
}
void unit_one_shot(){
    auto *m=a::audio_create({rate,1,1,64,sizeof(stereo)});CHECK(m);
    const auto clip=a::audio_load_pcm(m,stereo,clip_frames,2,rate);CHECK(clip.generation);
    auto voice=a::audio_play(m,clip,{1,0,false});CHECK(voice.generation);
    float out[32]{};
    CHECK(a::audio_set_master_gain(m,0)&&a::audio_mix(m,out,clip_frames-1)&&a::audio_is_playing(m,voice));
    CHECK(a::audio_mix(m,out,1)&&!a::audio_is_playing(m,voice));
    CHECK(a::audio_set_master_gain(m,1));
    const auto replacement=a::audio_play(m,clip,{1,0,false});
    CHECK(replacement.generation&&replacement.slot==voice.slot&&replacement.generation!=voice.generation&&!a::audio_is_playing(m,voice));
    CHECK(a::audio_mix(m,out,16)&&!a::audio_is_playing(m,replacement));expected(out,16,0,false,false);
    // Muted one-shot terminates once even when block extends far beyond end.
    voice=a::audio_play(m,clip,{1,0,false});CHECK(voice.generation);
    CHECK(a::audio_set_master_gain(m,0)&&a::audio_mix(m,out,16)&&!a::audio_is_playing(m,voice));
    for(float sample:out)CHECK(sample==0);
    CHECK(a::audio_unload(m,clip));a::audio_destroy(m);
}
void singleton(){
    auto *m=a::audio_create({rate,1,1,16,sizeof(float)});CHECK(m);
    const float sample=.375f;const auto clip=a::audio_load_pcm(m,&sample,1,1,rate);CHECK(clip.generation);
    const auto voice=a::audio_play(m,clip,{1,0,true});CHECK(voice.generation);
    float out[32]{};
    CHECK(a::audio_mix(m,out,16));for(float f:out)CHECK(f==sample);
    CHECK(a::audio_set_master_gain(m,0)&&a::audio_mix(m,out,16)&&a::audio_is_playing(m,voice));
    CHECK(a::audio_set_master_gain(m,1)&&a::audio_mix(m,out,16));for(float f:out)CHECK(f==sample);
    CHECK(a::audio_stop(m,voice));a::audio_destroy(m);
}
}
int main(){unit_loop(false);unit_loop(true);unit_one_shot();singleton();
    puts("Matched-rate PCM: stereo/point, 65537-frame muted loop, exact one-shot retirement/reuse and singleton PASS");}
