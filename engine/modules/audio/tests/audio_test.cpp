#include "veingine/audio.hpp"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

using namespace veingine;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                                  \
            abort();                                                                                         \
        }                                                                                                    \
    } while (false)

static bool near(float a, float b) { return fabsf(a - b) < 0.0001f; }

static void stereo_is(const float *out, const float *mono, size_t frames, float left, float right) {
    for (size_t i = 0; i < frames; ++i) {
        CHECK(near(out[2 * i], mono[i] * left));
        CHECK(near(out[2 * i + 1], mono[i] * right));
    }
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
    spatial_bus_test();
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
    CHECK(stats.callbacks > 0 && stats.frames_submitted > 0 && stats.submit_failures == 0);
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
    CHECK(audio_set_voice(mixer, device_voice, 0.3f, -0.2f));
    CHECK(audio_set_master_gain(mixer, 0.5f));
    CHECK(audio_set_voice_spatial(mixer, device_voice, {{0, 0, 2}, 1, 5}));
    CHECK(audio_set_listener(mixer, {{4, 0, 0}, {0, 0, 1}}));
    CHECK(audio_set_bus_gain(mixer, 0, 0.2f));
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
