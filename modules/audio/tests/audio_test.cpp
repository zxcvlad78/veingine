#include "veingine/audio/clip.hpp"
#include "veingine/audio/device.hpp"
#include "veingine/audio/mixer.hpp"
#include "veingine/audio/spatial.hpp"
#include "veingine/audio/voice.hpp"

#include <SDL3/SDL.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

using namespace veingine::audio;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                                  \
            abort();                                                                                         \
        }                                                                                                    \
    } while (false)

// Observe SDL-side peak allocation size without changing engine allocators.
// Hooks are installed before any SDL operation, and remain thread-safe when the
// later dummy audio tests start their callback thread.
static SDL_AtomicInt largest_sdl_allocation{};
static void record_allocation(size_t bytes) {
    const int size = bytes > INT_MAX ? INT_MAX : static_cast<int>(bytes);
    int old = SDL_GetAtomicInt(&largest_sdl_allocation);
    while (old < size && !SDL_CompareAndSwapAtomicInt(&largest_sdl_allocation, old, size))
        old = SDL_GetAtomicInt(&largest_sdl_allocation);
}
static void *SDLCALL tracked_malloc(size_t size) {
    record_allocation(size);
    return malloc(size);
}
static void *SDLCALL tracked_calloc(size_t count, size_t size) {
    if (size && count > SIZE_MAX / size)
        return nullptr;
    record_allocation(count * size);
    return calloc(count, size);
}
static void *SDLCALL tracked_realloc(void *ptr, size_t size) {
    record_allocation(size);
    return realloc(ptr, size);
}
static void SDLCALL tracked_free(void *ptr) { free(ptr); }

static bool near(float a, float b) { return fabsf(a - b) < 0.0001f; }

static void stereo_is(const float *out, const float *mono, size_t frames, float left, float right) {
    for (size_t i = 0; i < frames; ++i) {
        CHECK(near(out[2 * i], mono[i] * left));
        CHECK(near(out[2 * i + 1], mono[i] * right));
    }
}

static void coefficient_ramp(){
    auto *m=audio_create({48000,1,1,8,64,1,4});
    CHECK(m);
    const float constant[]{.5f,.5f};
    const auto clip=audio_load_pcm(m,constant,2,1,48000);
    CHECK(clip.generation);
    const auto voice=audio_play_spatial(m,clip,{1,0,true},0,{{0,0,0},1,2});
    CHECK(voice.generation);
    float out[12]{};
    CHECK(audio_mix(m,out,1)&&near(out[0],.5f)&&near(out[1],.5f));
    CHECK(audio_begin_update(m)&&audio_set_listener(m,{{10,0,0},{1,0,0}}));
    audio_end_update(m);
    CHECK(audio_mix(m,out,2));
    const float down_first[]{.5f,.375f};
    stereo_is(out,down_first,2,1,1);
    CHECK(audio_mix(m,out,4));
    const float down_tail[]{.25f,.125f,0,0};
    stereo_is(out,down_tail,4,1,1);
    CHECK(audio_begin_update(m)&&audio_set_voice_spatial(m,voice,{{10,0,0},1,2}));
    audio_end_update(m);
    CHECK(audio_mix(m,out,6));
    const float up[]{0,.125f,.25f,.375f,.5f,.5f};
    stereo_is(out,up,6,1,1);
    AudioMixStats stats{};
    CHECK(audio_mix_stats(m,&stats)&&!stats.clipped_samples&&near(stats.preclip_peak,.5f));
    audio_destroy(m);
}
static void silent_clock(){
    // Compare the resumed voice to a continuously audible reference,
    // including noninteger rates, repeated loop wraps and one-shot finish.
    const float pcm[]{.1f,-.2f,.3f,.4f,-.6f,.2f,-.1f,.8f,.3f,-.4f,.7f,-.9f,.2f,.6f};
    const uint32_t rates[]{32000,44100,48000,96000,1,uint32_t(INT_MAX)};
    const size_t blocks[]{1,17,3,64,5,31};
    const bool modes[]{false,true};
    for(uint32_t rate:rates)for(bool loop:modes){
        auto *silent=audio_create({48000,1,1,64,sizeof(pcm)});
        auto *reference=audio_create({48000,1,1,64,sizeof(pcm)});
        CHECK(silent&&reference);
        const auto a=audio_load_pcm(silent,pcm,7,2,rate),b=audio_load_pcm(reference,pcm,7,2,rate);
        const auto va=audio_play_spatial(silent,a,{.8f,0,loop},0,{{0,0,0},1,2});
        const auto vb=audio_play_spatial(reference,b,{.8f,0,loop},0,{{0,0,0},1,2});
        CHECK(va.generation&&vb.generation);
        float out[128]{},expected[128]{};
        for(unsigned pass=0;pass<4;++pass){
            CHECK(audio_set_listener(silent,{{100,0,0},{1,0,0}}));
            for(size_t n:blocks){
                CHECK(audio_mix(silent,out,n)&&audio_mix(reference,expected,n));
                for(size_t j=0;j<n*2;++j)CHECK(out[j]==0);
                CHECK(audio_is_playing(silent,va)==audio_is_playing(reference,vb));
            }
            CHECK(audio_set_listener(silent,{{0,0,0},{1,0,0}}));
            CHECK(audio_mix(silent,out,64)&&audio_mix(reference,expected,64)&&!memcmp(out,expected,sizeof(out)));
            CHECK(audio_is_playing(silent,va)==audio_is_playing(reference,vb));
            AudioBusMixStats x{},y{};CHECK(audio_bus_mix_stats(silent,0,&x)&&audio_bus_mix_stats(reference,0,&y)&&
                x.voices==y.voices&&x.predicted_peak==y.predicted_peak&&x.scale==y.scale);
        }
        CHECK(audio_unload(silent,a)&&audio_unload(reference,b)&&!audio_is_playing(silent,va)&&!audio_is_playing(reference,vb));
        audio_destroy(silent);audio_destroy(reference);
    }
    // A gain-zero bus or master must not freeze an in-progress dezipper.
    auto *silent=audio_create({48000,1,1,64,sizeof(pcm),1,17});
    auto *reference=audio_create({48000,1,1,64,sizeof(pcm),1,17});
    CHECK(silent&&reference);
    const auto a=audio_load_pcm(silent,pcm,7,2,44100),b=audio_load_pcm(reference,pcm,7,2,44100);
    const auto va=audio_play(silent,a,{.8f,0,true}),vb=audio_play(reference,b,{.8f,0,true});
    CHECK(va.generation&&vb.generation);
    float out[128]{},expected[128]{};
    for(unsigned stage=0;stage<2;++stage){
        CHECK(stage?audio_set_bus_gain(silent,0,0):audio_set_master_gain(silent,0));
        CHECK(audio_set_voice(silent,va,.3f,.25f)&&audio_set_voice(reference,vb,.3f,.25f));
        CHECK(audio_mix(silent,out,7)&&audio_mix(reference,expected,7));
        for(size_t j=0;j<14;++j)CHECK(out[j]==0);
        CHECK(stage?audio_set_bus_gain(silent,0,1):audio_set_master_gain(silent,1));
        CHECK(audio_mix(silent,out,64)&&audio_mix(reference,expected,64)&&!memcmp(out,expected,sizeof(out)));
        CHECK(audio_set_voice(silent,va,.8f,0)&&audio_set_voice(reference,vb,.8f,0));
        CHECK(audio_mix(silent,out,64)&&audio_mix(reference,expected,64)&&!memcmp(out,expected,sizeof(out)));
    }
    audio_destroy(silent);audio_destroy(reference);
}
static void wav_test(AudioMixer *mixer) {
    // PCM16 mono WAV, 24000 Hz, 2 frames: zero, 0.5.
    const unsigned char wav[] = {'R',  'I',  'F', 'F', 40,   0,    0, 0, 'W', 'A', 'V', 'E',
                                 'f',  'm',  't', ' ', 16,   0,    0, 0, 1,   0,   1,   0,
                                 0xc0, 0x5d, 0,   0,   0x80, 0xbb, 0, 0, 2,   0,   16,  0,
                                 'd',  'a',  't', 'a', 4,    0,    0, 0, 0,   0,   0,   0x40};
    char path[] = "/tmp/veingine-wav-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    CHECK(write(fd, wav, sizeof(wav)) == static_cast<ssize_t>(sizeof(wav)));
    CHECK(close(fd) == 0);
    const AudioClipId clip = audio_load_wav(mixer, path);
    CHECK(unlink(path) == 0);
    CHECK(clip.generation != 0);
    CHECK(audio_play(mixer, clip, {1, 0, false}).generation != 0);
    float out[8];
    CHECK(audio_mix(mixer, out, 4));
    const float expected[]{0, 0.25f, 0.5f, 0.5f};
    stereo_is(out, expected, 4, 1, 1);
    CHECK(audio_unload(mixer, clip));
    CHECK(!audio_load_wav(mixer, path).generation);
}

static void put16(uint8_t *p, uint16_t n) {
    p[0] = static_cast<uint8_t>(n);
    p[1] = static_cast<uint8_t>(n >> 8);
}
static void put32(uint8_t *p, uint32_t n) {
    put16(p, static_cast<uint16_t>(n));
    put16(p + 2, static_cast<uint16_t>(n >> 16));
}
static AudioClipId load_wav_fixture(AudioMixer *mixer, const uint8_t *bytes, size_t count) {
    char path[] = "/tmp/veingine-wav-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    CHECK(write(fd, bytes, count) == static_cast<ssize_t>(count));
    CHECK(close(fd) == 0);
    const AudioClipId result = audio_load_wav(mixer, path);
    CHECK(unlink(path) == 0);
    return result;
}
static size_t wave_fixture(uint8_t *out, uint16_t encoding, uint16_t channels, uint16_t bits,
                           const uint8_t *pcm, uint32_t length, uint32_t channel_mask = 0) {
    // Include a padded unknown chunk and a data-before-format arrangement.
    memcpy(out, "RIFF", 4);
    memcpy(out + 8, "WAVEJUNK", 8);
    put32(out + 16, 1);
    out[20] = 0xfe;
    out[21] = 0;
    memcpy(out + 22, "data", 4);
    put32(out + 26, length);
    memcpy(out + 30, pcm, length);
    size_t off = 30 + length;
    if (length & 1u)
        out[off++] = 0;
    memcpy(out + off, "fmt ", 4);
    const uint32_t format_size = encoding == 0xfffe ? 40 : 16;
    put32(out + off + 4, format_size);
    uint8_t *fmt = out + off + 8;
    memset(fmt, 0, format_size);
    put16(fmt, encoding);
    put16(fmt + 2, channels);
    put32(fmt + 4, 48000);
    put32(fmt + 8, 48000 * channels * (bits / 8));
    put16(fmt + 12, channels * (bits / 8));
    put16(fmt + 14, bits);
    if (encoding == 0xfffe) {
        put16(fmt + 16, 22);
        put16(fmt + 18, bits);
        put32(fmt + 20, channel_mask);
        const uint8_t subtype[]{1, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};
        memcpy(fmt + 24, subtype, sizeof(subtype));
    }
    off += 8 + format_size;
    put32(out + 4, static_cast<uint32_t>(off - 8));
    return off;
}
static void wav_validation_test() {
    AudioMixer *mixer = audio_create({48000, 1, 1, 8, 16});
    CHECK(mixer);
    uint8_t wav[128]{};
    float out[8];
    const uint8_t pcm8[]{0, 128, 255};
    size_t size = wave_fixture(wav, 1, 1, 8, pcm8, sizeof(pcm8));
    auto id = load_wav_fixture(mixer, wav, size);
    CHECK(id.generation);
    CHECK(audio_play(mixer, id, {1, 0, false}).generation);
    CHECK(audio_mix(mixer, out, 3));
    const float expected8[]{-1, 0, 127.0f / 128};
    stereo_is(out, expected8, 3, 1, 1);
    CHECK(audio_unload(mixer, id));
    const uint8_t pcm24[]{0, 0, 0x80, 0, 0, 0x40};
    size = wave_fixture(wav, 0xfffe, 2, 24, pcm24, sizeof(pcm24));
    id = load_wav_fixture(mixer, wav, size);
    CHECK(id.generation);
    CHECK(audio_play(mixer, id, {1, 0, false}).generation);
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], -1) && near(out[1], 0.5f));
    CHECK(audio_unload(mixer, id));
    wav[size - 1] ^= 1; // corrupt subtype GUID
    CHECK(!load_wav_fixture(mixer, wav, size).generation);
    const uint8_t pcm16[]{0, 0x80, 0, 0x40};
    // FC|LFE is two channels but it is NOT FL/FR stereo.
    size = wave_fixture(wav, 0xfffe, 2, 16, pcm16, sizeof(pcm16), 0x0c);
    CHECK(!load_wav_fixture(mixer, wav, size).generation);
    size = wave_fixture(wav, 0xfffe, 2, 16, pcm16, sizeof(pcm16), 0x03);
    id = load_wav_fixture(mixer, wav, size);
    CHECK(id.generation && audio_play(mixer, id, {1, 0, false}).generation);
    CHECK(audio_mix(mixer, out, 1) && near(out[0], -1) && near(out[1], .5f));
    CHECK(audio_unload(mixer, id));
    size = wave_fixture(wav, 0xfffe, 1, 16, pcm16, 2, 0x01); // explicitly front-left, not centered mono
    CHECK(!load_wav_fixture(mixer, wav, size).generation);
    size = wave_fixture(wav, 0xfffe, 1, 16, pcm16, 2, 0x04);
    id = load_wav_fixture(mixer, wav, size);
    CHECK(id.generation && audio_play(mixer, id, {1, 0, false}).generation);
    CHECK(audio_mix(mixer, out, 1) && near(out[0], -1) && near(out[1], -1));
    CHECK(audio_unload(mixer, id));
    const uint8_t fp[]{0, 0, 0x80, 0xbf, 0, 0, 0x00, 0x3f}; // -1, 0.5
    size = wave_fixture(wav, 3, 1, 32, fp, sizeof(fp));
    id = load_wav_fixture(mixer, wav, size);
    CHECK(id.generation);
    CHECK(audio_play(mixer, id, {1, 0, false}).generation);
    CHECK(audio_mix(mixer, out, 2));
    const float expected32[]{-1, 0.5f};
    stereo_is(out, expected32, 2, 1, 1);
    CHECK(audio_unload(mixer, id));
    wav[33] = 0x7f; // first sample becomes 0x7f800000 (+infinity)
    CHECK(!load_wav_fixture(mixer, wav, size).generation);
    const uint8_t full[]{0, 128, 255, 1, 2}; // 5 float frames would exceed 16-byte budget
    size = wave_fixture(wav, 1, 1, 8, full, sizeof(full));
    CHECK(!load_wav_fixture(mixer, wav, size).generation);
    size = wave_fixture(wav, 1, 1, 8, pcm8, sizeof(pcm8));
    CHECK(!load_wav_fixture(mixer, wav, size - 1).generation); // RIFF extent exceeds file
    put32(wav + 26, UINT32_MAX);                               // invalid data extent, overflow-resistant
    CHECK(!load_wav_fixture(mixer, wav, size).generation);
    size = wave_fixture(wav, 1, 2, 16, pcm8, sizeof(pcm8)); // incomplete frame
    CHECK(!load_wav_fixture(mixer, wav, size).generation);
    size = wave_fixture(wav, 1, 1, 8, pcm8, sizeof(pcm8));
    memcpy(wav + size, "data", 4);
    put32(wav + size + 4, 0); // duplicate data chunk
    put32(wav + 4, static_cast<uint32_t>(size));
    CHECK(!load_wav_fixture(mixer, wav, size + 8).generation);
    size = wave_fixture(wav, 1, 1, 8, pcm8, sizeof(pcm8));
    id = load_wav_fixture(mixer, wav, size); // rejection never consumes slot/budget
    CHECK(id.generation && audio_unload(mixer, id));
    // Oversized sparse WAV. The previous SDL_LoadWAV implementation made
    // a file-sized decoder allocation before checking the 16-byte budget.
    constexpr uint32_t payload = 1024 * 1024;
    uint8_t header[]{'R', 'I', 'F', 'F', 36, 0, 16,  0,   'W', 'A',  'V',  'E', 'f', 'm', 't',
                     ' ', 16,  0,   0,   0,  1, 0,   1,   0,   0x80, 0xbb, 0,   0,   0,   0x77,
                     1,   0,   2,   0,   16, 0, 'd', 'a', 't', 'a',  0,    0,   16,  0};
    put32(header + 4, payload + 36);
    put32(header + 40, payload);
    char path[] = "/tmp/veingine-wav-budget-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    CHECK(write(fd, header, sizeof(header)) == static_cast<ssize_t>(sizeof(header)));
    CHECK(ftruncate(fd, payload + sizeof(header)) == 0 && close(fd) == 0);
    SDL_SetAtomicInt(&largest_sdl_allocation, 0);
    CHECK(!audio_load_wav(mixer, path).generation);
    const int largest = SDL_GetAtomicInt(&largest_sdl_allocation);
    CHECK(largest >= 0 && static_cast<uint32_t>(largest) < payload);
    CHECK(unlink(path) == 0);
    printf("WAV budget: 16-byte PCM budget, 1 MiB source rejected, peak SDL allocation=%d bytes\n", largest);
    audio_destroy(mixer);
}

static void spatial_bus_test() {
    CHECK(!audio_create({48000, 2, 4, 64, 128, 0}));
    AudioMixer *mixer = audio_create({48000, 2, 4, 64, 128, 3});
    CHECK(mixer);
    const float mono[]{1};
    const float stereo[]{0.6f, 0.2f};
    const AudioClipId clip = audio_load_pcm(mixer, mono, 1, 1, 48000);
    const AudioClipId clip2 = audio_load_pcm(mixer, stereo, 1, 2, 48000);
    CHECK(clip.generation && clip2.generation);
    CHECK(!audio_play_on_bus(mixer, clip, {1, 0, true}, 3).generation);
    CHECK(!audio_set_bus_gain(mixer, 3, 0.5f));
    CHECK(!audio_set_master_gain(mixer, NAN));
    CHECK(!audio_set_listener(mixer, {{0, 0, 0}, {0, 0, 0}}));
    CHECK(!audio_play_spatial(mixer, clip, {1, 0, true}, 1, {{2, 0, 0}, 1, 1}).generation);
    CHECK(!audio_play_spatial(mixer, clip, {1, 0, true}, 1, {{NAN, 0, 0}, 1, 5}).generation);
    AudioVoiceId voice = audio_play_spatial(mixer, clip, {1, 0, true}, 1, {{2, 0, 0}, 1, 5});
    CHECK(voice.generation);
    float out[2];
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0) && near(out[1], 0.375f));
    CHECK(audio_set_bus_gain(mixer, 1, 0.5f));
    CHECK(audio_set_master_gain(mixer, 0.5f));
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0) && near(out[1], 0.09375f));
    CHECK(audio_set_listener(mixer, {{0, 0, 0}, {-2, 0, 0}})); // nonunit right accepted
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.09375f) && near(out[1], 0));
    CHECK(audio_set_listener(mixer, {{2, 0, 0}, {1, 0, 0}})); // coincident source
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.25f) && near(out[1], 0.25f));
    CHECK(audio_set_voice_spatial(mixer, voice, {{7, 0, 0}, 1, 5})); // exact range limit
    CHECK(audio_mix(mixer, out, 1));
    CHECK(out[0] == 0 && out[1] == 0);
    CHECK(audio_is_playing(mixer, voice));
    CHECK(audio_set_voice_bus(mixer, voice, 2));
    CHECK(audio_set_voice_spatial(mixer, voice, {{2, 0, 1}, 1, 5}));
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.5f) && near(out[1], 0.5f));
    CHECK(audio_set_voice_spatial(mixer, voice, {{2, 0, -1}, 1, 5})); // rear center
    CHECK(audio_set_voice(mixer, voice, 1, -0.5f));
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.5f) && near(out[1], 0.25f));
    CHECK(audio_clear_voice_spatial(mixer, voice));
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.5f) && near(out[1], 0.25f));
    CHECK(audio_stop(mixer, voice));
    CHECK(!audio_set_voice_spatial(mixer, voice, {{0, 0, 0}, 1, 5}));
    CHECK(!audio_set_voice_bus(mixer, voice, 0));
    CHECK(!audio_clear_voice_spatial(mixer, voice));
    const AudioVoiceId point = audio_play_spatial(mixer, clip2, {1, 0, true}, 0, {{3, 0, 0}, 1, 5});
    CHECK(point.generation);
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0) && near(out[1], 0.2f)); // spatial stereo downmix
    CHECK(audio_clear_voice_spatial(mixer, point));
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.3f) && near(out[1], 0.1f)); // original stereo restored
    CHECK(audio_stop(mixer, point));
    CHECK(audio_set_bus_gain(mixer, 1, 0));
    const AudioVoiceId muted = audio_play_on_bus(mixer, clip, {1, 0, false}, 1);
    CHECK(muted.generation);
    CHECK(audio_mix(mixer, out, 1));
    CHECK(out[0] == 0 && out[1] == 0 && !audio_is_playing(mixer, muted));
    // Master gain is applied before saturation, not after it.
    CHECK(audio_set_master_gain(mixer, 0.25f));
    CHECK(audio_play_on_bus(mixer, clip, {1, 0, true}, 0).generation);
    CHECK(audio_play_on_bus(mixer, clip, {1, 0, true}, 2).generation);
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.5f) && near(out[1], 0.5f));
    audio_destroy(mixer);
}

static void bus_peak_budget_test() {
    AudioMixer *m=audio_create({48000,1,4,64,128,2});
    CHECK(m);
    const float samples[]{1.f};const auto clip=audio_load_pcm(m,samples,1,1,48000);
    CHECK(clip.generation);
    CHECK(!audio_set_bus_peak_budget(m,2,.6f,.2f)&&!audio_set_bus_peak_budget(m,0,NAN,.2f)&&
          !audio_set_bus_peak_budget(m,0,.6f,0));
    CHECK(audio_set_bus_peak_budget(m,0,.6f,.2f));
    auto first=audio_play_on_bus(m,clip,{1,0,true},0);
    auto second=audio_play_spatial(m,clip,{1,0,true},0,{{0,0,0},1,5});
    CHECK(first.generation&&second.generation);
    float out[2]{};
    CHECK(audio_mix(m,out,1)&&near(out[0],.6f)&&near(out[1],.6f));
    AudioBusMixStats bus{};AudioMixStats stats{};
    CHECK(audio_bus_mix_stats(m,0,&bus)&&bus.voices==2&&near(bus.scale,.3f)&&near(bus.predicted_peak,.6f));
    CHECK(audio_mix_stats(m,&stats)&&!stats.clipped_samples&&near(stats.preclip_peak,.6f));
    // A real distant voice contributes zero headroom pressure; release is
    // gradual, never a one-block upward jump, and remains inside the bound.
    CHECK(audio_set_voice_spatial(m,second,{{0,5,0},1,5}));
    CHECK(audio_mix(m,out,1)&&out[0]>.3f&&out[0]<.6f);
    CHECK(audio_bus_mix_stats(m,0,&bus)&&bus.scale>.3f&&bus.scale<.6f);
    float block[128]{};
    for(uint32_t i=0;i<2000;++i)CHECK(audio_mix(m,block,64));
    CHECK(audio_bus_mix_stats(m,0,&bus)&&bus.scale>.599f&&bus.predicted_peak<=.60001f);
    CHECK(audio_set_voice_spatial(m,second,{{0,0,0},1,5}));
    CHECK(audio_mix(m,out,1)&&near(out[0],.6f)&&near(out[1],.6f));
    CHECK(audio_mix_stats(m,&stats)&&!stats.clipped_samples&&stats.preclip_peak<=.60001f);
    // Disabled budgets preserve prior clipping behavior and telemetry
    // exposes the unclamped peak rather than disguising overload.
    CHECK(audio_set_bus_peak_budget(m,0,0,.2f));
    CHECK(audio_mix(m,out,1)&&near(out[0],1)&&near(out[1],1));
    CHECK(audio_mix_stats(m,&stats)&&stats.clipped_samples==2&&near(stats.preclip_peak,2));
    audio_destroy(m);
}

static void negative_pcm_peak_test(){
    AudioMixer *m=audio_create({48000,1,1,8,64,1});CHECK(m);
    const float malformed[]{.1f,INFINITY};CHECK(!audio_load_pcm(m,malformed,2,1,48000).generation);
    const float samples[]{.2f,-.8f};auto clip=audio_load_pcm(m,samples,2,1,48000);CHECK(clip.generation);
    CHECK(audio_set_bus_peak_budget(m,0,.4f,.1f));
    CHECK(audio_play(m,clip,{1,0,false}).generation);
    float out[4]{};CHECK(audio_mix(m,out,2));
    CHECK(near(out[0],.1f)&&near(out[1],.1f)&&near(out[2],-.4f)&&near(out[3],-.4f));
    AudioBusMixStats stats{};CHECK(audio_bus_mix_stats(m,0,&stats)&&near(stats.scale,.5f)&&near(stats.predicted_peak,.4f));
    audio_destroy(m);
}

static void resample_limit_test() {
    // Exact capacity, higher and non-integral sample rates, a loop which
    // advances across multiple source periods, and chunk-boundary equality.
    AudioMixer *mixer = audio_create({48000, 1, 1, 8, 8 * sizeof(float)});
    CHECK(mixer);
    const float samples[]{0, 0.2f, 0.4f, 0.6f, 0.8f, 1, 0.4f, 0.2f};
    const auto high = audio_load_pcm(mixer, samples, 8, 1, 96000);
    CHECK(high.generation);
    CHECK(!audio_load_pcm(mixer, samples, 1, 1, 48000).generation);
    const auto high_voice = audio_play(mixer, high, {1, 0, false});
    CHECK(high_voice.generation);
    CHECK(!audio_play(mixer, high, {1, 0, false}).generation);
    float out[16];
    CHECK(audio_mix(mixer, out, 4));
    const float half[]{0, 0.4f, 0.8f, 0.4f};
    stereo_is(out, half, 4, 1, 1);
    CHECK(!audio_is_playing(mixer, high_voice));
    CHECK(audio_unload(mixer, high));
    const auto fractional = audio_load_pcm(mixer, samples, 8, 1, 72000);
    CHECK(fractional.generation);
    const auto fractional_voice = audio_play(mixer, fractional, {1, 0, true});
    CHECK(fractional_voice.generation);
    CHECK(audio_mix(mixer, out, 8));
    const float fractional_expected[]{0, 0.3f, 0.6f, 0.9f, 0.4f, 0.1f, 0.2f, 0.5f};
    stereo_is(out, fractional_expected, 8, 1, 1);
    CHECK(audio_stop(mixer, fractional_voice));
    CHECK(audio_play(mixer, fractional, {1, 0, true}).generation);
    float split[16];
    CHECK(audio_mix(mixer, split, 3));
    CHECK(audio_mix(mixer, split + 6, 5));
    for (size_t i = 0; i < 16; ++i)
        CHECK(near(split[i], out[i]));
    CHECK(audio_unload(mixer, fractional));
    const auto tiny = audio_load_pcm(mixer, samples + 4, 2, 1, 480000);
    CHECK(tiny.generation);
    CHECK(audio_play(mixer, tiny, {1, 0, true}).generation);
    CHECK(audio_mix(mixer, out, 8));
    const float tiny_expected[]{0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f};
    stereo_is(out, tiny_expected, 8, 1, 1);
    CHECK(!audio_mix(mixer, nullptr, 1));
    CHECK(audio_mix(mixer, nullptr, 0));
    CHECK(!audio_mix(mixer, out, SIZE_MAX));
    audio_destroy(mixer);
}

int main() {
    CHECK(SDL_SetMemoryFunctions(tracked_malloc, tracked_calloc, tracked_realloc, tracked_free));
    coefficient_ramp();silent_clock();
    wav_validation_test();
    spatial_bus_test();
    bus_peak_budget_test();
    negative_pcm_peak_test();
    resample_limit_test();
    CHECK(!audio_create({0, 1, 1, 1, 1}));
    AudioMixer *mixer = audio_create({48000, 2, 2, 64, 64});
    CHECK(mixer);
    float samples[]{0, 0.5f, 1};
    const AudioClipId clip = audio_load_pcm(mixer, samples, 3, 1, 24000);
    CHECK(clip.generation);
    samples[1] = -1; // loaded data is owned by mixer
    CHECK(!audio_load_pcm(mixer, samples, 3, 3, 24000).generation);
    float bad[]{NAN};
    CHECK(!audio_load_pcm(mixer, bad, 1, 1, 24000).generation);
    float over[16]{};
    CHECK(!audio_load_pcm(mixer, over, 16, 1, 48000).generation);
    float out[20];
    CHECK(audio_mix(mixer, out, 10));
    for (float v : out)
        CHECK(v == 0);
    const AudioVoiceId voice = audio_play(mixer, clip, {1, -0.5f, false});
    CHECK(voice.generation);
    CHECK(audio_mix(mixer, out, 2));
    const float first[]{0, 0.25f};
    stereo_is(out, first, 2, 1, 0.5f);
    CHECK(audio_mix(mixer, out, 6));
    const float second[]{0.5f, 0.75f, 1, 1, 0, 0};
    stereo_is(out, second, 6, 1, 0.5f);
    CHECK(!audio_is_playing(mixer, voice));
    const auto loop = audio_play(mixer, clip, {1, 0, true});
    CHECK(loop.generation);
    CHECK(!audio_stop(mixer, voice));
    CHECK(audio_mix(mixer, out, 8));
    const float wrap[]{0, 0.25f, 0.5f, 0.75f, 1, 0.5f, 0, 0.25f};
    stereo_is(out, wrap, 8, 1, 1);
    const float stereo[]{1, -1, 0.75f, -0.75f};
    const auto clip2 = audio_load_pcm(mixer, stereo, 2, 2, 48000);
    CHECK(clip2.generation);
    CHECK(!audio_load_pcm(mixer, samples, 3, 1, 48000).generation);
    const auto v2 = audio_play(mixer, clip2, {1, 0, true});
    CHECK(v2.generation);
    CHECK(!audio_play(mixer, clip2, {1, 0, false}).generation);
    CHECK(audio_set_voice(mixer, loop, 1, 1));
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 1) && near(out[1], -0.5f));
    CHECK(audio_stop(mixer, loop));
    CHECK(audio_set_voice(mixer, v2, 0.5f, 0));
    CHECK(audio_mix(mixer, out, 1));
    CHECK(near(out[0], 0.375f) && near(out[1], -0.375f));
    CHECK(audio_set_voice(mixer, v2, 1, 0));
    const auto v3 = audio_play(mixer, clip2, {1, 0, true});
    CHECK(v3.generation);
    CHECK(audio_mix(mixer, out, 1));
    CHECK(out[0] == 1 && out[1] == -1);
    CHECK(audio_unload(mixer, clip2));
    CHECK(!audio_is_playing(mixer, v2) && !audio_is_playing(mixer, v3));
    CHECK(audio_unload(mixer, clip));
    CHECK(!audio_unload(mixer, clip));
    CHECK(!audio_play(mixer, clip, {1, 0, false}).generation);
    wav_test(mixer);
    // Device test explicitly uses dummy SDL backend so no user audio is played.
    CHECK(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));
    size_t devices_count = 0;
    CHECK(audio_list_devices(mixer, nullptr, 0, &devices_count) && devices_count > 0);
    uint32_t device_id = 0;
    CHECK(audio_list_devices(mixer, &device_id, 1, &devices_count) && device_id != 0);
    size_t name_bytes = 0;
    CHECK(audio_device_name(mixer, device_id, nullptr, 0, &name_bytes) && name_bytes > 1);
    auto *name = static_cast<char *>(malloc(name_bytes));
    CHECK(name);
    CHECK(!audio_device_name(mixer, device_id, name, 1, &name_bytes));
    CHECK(audio_device_name(mixer, device_id, name, name_bytes, &name_bytes));
    CHECK(name[0] && name[name_bytes - 1] == 0);
    printf("Audio dummy device: %s (%u)\n", name, device_id);
    free(name);
    const float tone[]{0.1f, 0.2f};
    const auto device_clip = audio_load_pcm(mixer, tone, 2, 1, 48000);
    CHECK(device_clip.generation);
    const auto device_voice = audio_play(mixer, device_clip, {1, 0, true});
    CHECK(device_voice.generation);
    CHECK(!audio_open_device(mixer, SDL_AUDIO_DEVICE_DEFAULT_RECORDING));
    CHECK(!audio_device_name(mixer, SDL_AUDIO_DEVICE_DEFAULT_RECORDING, nullptr, 0, &name_bytes));
    CHECK(audio_open_device(mixer, device_id));
    CHECK(!audio_mix(mixer, out, 1));
    AudioBackendStats stats{};
    const Uint64 until = SDL_GetTicks() + 2000;
    do {
        SDL_Delay(10);
        CHECK(audio_backend_stats(mixer, &stats));
    } while (stats.frames_submitted == 0 && SDL_GetTicks() < until);
    CHECK(stats.callbacks > 0 && stats.frames_submitted > 0 && stats.submit_failures == 0&&
          stats.device_sample_rate&&stats.device_buffer_frames);
    printf("SDL dummy device period: %u frames at %uHz (%.1fms)\n",stats.device_buffer_frames,
        stats.device_sample_rate,1000.*stats.device_buffer_frames/stats.device_sample_rate);
    // Dummy cadence must continue after initial prefill. Use a wide deadline
    // and rate window to avoid implying hard-real-time hardware guarantees.
    const AudioBackendStats initial_stats = stats;
    const Uint64 cadence_start = SDL_GetTicks();
    SDL_Delay(200);
    CHECK(audio_backend_stats(mixer, &stats));
    const Uint64 elapsed = SDL_GetTicks() - cadence_start;
    const uint64_t expected_frames = elapsed * 48000 / 1000;
    const uint64_t submitted = stats.frames_submitted - initial_stats.frames_submitted;
    CHECK(stats.callbacks > initial_stats.callbacks && stats.submit_failures == 0);
    CHECK(submitted >= expected_frames / 4 && submitted <= expected_frames * 4);
    printf("Audio dummy cadence: %llu frames in %llu ms, %llu callbacks\n",
           static_cast<unsigned long long>(submitted), static_cast<unsigned long long>(elapsed),
           static_cast<unsigned long long>(stats.callbacks - initial_stats.callbacks));
    CHECK(audio_begin_update(mixer));
    CHECK(audio_set_voice(mixer, device_voice, 0.3f, -0.2f));
    CHECK(audio_set_master_gain(mixer, 0.5f));
    CHECK(audio_set_voice_spatial(mixer, device_voice, {{0, 0, 2}, 1, 5}));
    CHECK(audio_set_listener(mixer, {{4, 0, 0}, {0, 0, 1}}));
    CHECK(audio_set_bus_gain(mixer, 0, 0.2f));
    audio_end_update(mixer);
    CHECK(audio_unload(mixer, device_clip));
    CHECK(!audio_is_playing(mixer, device_voice));
    audio_close_device(mixer);
    CHECK(audio_mix(mixer, out, 1) && out[0] == 0 && out[1] == 0);
    CHECK(audio_open_device(mixer));
    audio_destroy(mixer);
    printf("Audio tests PASS: SDL dummy callbacks=%llu, frames=%llu, failures=%llu\n",
           static_cast<unsigned long long>(stats.callbacks),
           static_cast<unsigned long long>(stats.frames_submitted),
           static_cast<unsigned long long>(stats.submit_failures));
}
