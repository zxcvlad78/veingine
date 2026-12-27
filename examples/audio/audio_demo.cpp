#include "../benchmark_util.hpp"
#include "veingine/audio/clip.hpp"
#include "veingine/audio/device.hpp"
#include "veingine/audio/mixer.hpp"
#include "veingine/audio/spatial.hpp"
#include "veingine/audio/voice.hpp"

#include <SDL3/SDL.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace veingine::audio;
namespace example = veingine::examples;

// Standalone diagnostic data, not game assets. A one-second integral-period
// harmonic tone avoids a discontinuity when looping and needs no source files.
static AudioClipId make_tone(AudioMixer *mixer, uint32_t rate, uint32_t channels, float hz) {
    auto *pcm = static_cast<float *>(malloc(static_cast<size_t>(rate) * channels * sizeof(float)));
    if (!pcm)
        return {};
    const double tau = 2.0 * acos(-1.0);
    for (uint32_t i = 0; i < rate; ++i) {
        const double phase = tau * hz * i / rate;
        const float left = static_cast<float>(0.6 * sin(phase) + 0.15 * sin(phase * 2));
        pcm[static_cast<size_t>(i) * channels] = left;
        if (channels == 2)
            pcm[static_cast<size_t>(i) * channels + 1] =
                static_cast<float>(0.5 * sin(phase) + 0.15 * cos(phase * 3));
    }
    const auto id = audio_load_pcm(mixer, pcm, rate, channels, rate);
    free(pcm);
    return id;
}

static bool bench(uint32_t voices,bool distant=false) {
    // 256-frame output blocks are suitable for measuring a game audio mixer;
    // 48 kHz, three resident assets, differing rates/types and mixed spatial/UI
    // playback. All slots are populated and all setup happens before timing.
    constexpr uint32_t rate = 48000, block = 256, repetitions = 512, warmup = 64;
    constexpr uint32_t sample_rates[]{44100, 48000, 32000};
    AudioMixer *mixer = audio_create({rate, 3, voices, block, 2 * 1024 * 1024, 2, distant?64u:0u});
    if (!mixer)
        return false;
    AudioClipId clips[3]{};
    bool ok = true;
    for (uint32_t i = 0; i < 3; ++i) {
        clips[i] = make_tone(mixer, sample_rates[i], i == 1 ? 2 : 1, 180.0f + 90.0f * i);
        if (!clips[i].generation)
            ok = false;
    }
    for (uint32_t i = 0; ok && i < voices; ++i) {
        const AudioPlay options{0.25f / sqrtf(static_cast<float>(voices)), 0, true};
        const uint32_t bus = i % 2;
        AudioVoiceId voice{};
        if(distant){
            // Two nearby clusters (one audible at a time), the remaining
            // voices lie outside both camera positions. Keep all voices live.
            const uint32_t group=i%8;
            const float x=group==1?100.f:0.f;
            const float z=group<2?2.f+float(i%7):200.f;
            voice=audio_play_spatial(mixer,clips[i%3],options,bus,{{x,0,z},1,18});
        }else if (i % 3 == 0) {
            voice = audio_play_on_bus(mixer, clips[i % 3], options, bus);
        } else {
            const float x = static_cast<float>(i % 9) - 4.0f;
            const float z = static_cast<float>(i % 7) + 1.0f;
            voice = audio_play_spatial(mixer, clips[i % 3], options, bus, {{x, 0, z}, 1, 18});
        }
        if (!voice.generation)
            ok = false;
    }
    float out[block * 2];
    double times[repetitions]{};
    double checksum = 0;
    uint64_t digest=14695981039346656037ull;
    for (uint32_t i = 0; ok && i < warmup + repetitions; ++i) {
        if(distant&&i%32==0)
            ok=audio_set_listener(mixer,{{(i/32)%2?100.f:0.f,0,0},{1,0,0}});
        uint64_t start{}, elapsed{};
        ok = ok && example::monotonic_ns(&start) && audio_mix(mixer, out, block) &&
             example::elapsed_ns(start, &elapsed);
        if (ok && i >= warmup) {
            times[i - warmup] = elapsed / 1000.0;
            // Consume every block outside timed region and reject silent work.
            for (float sample : out){
                checksum += fabsf(sample);
                uint32_t bits{};memcpy(&bits,&sample,sizeof(bits));
                digest=(digest^bits)*1099511628211ull;
            }
        }
    }
    if (ok && checksum > 0) {
        qsort(times, repetitions, sizeof(*times), veingine::examples::compare_samples<double>);
        const double p50 = times[veingine::examples::percentile_index(repetitions, 50)],
                     p95 = times[veingine::examples::percentile_index(repetitions, 95)];
        printf("%s %4u voices: p50=%8.3f us, p95=%8.3f us, block budget=%8.3f us, checksum=%.3f digest=%016llx\n",
               distant?"spatial-distant":"dense",voices,p50,p95,block*1000000.0/rate,checksum,(unsigned long long)digest);
    } else
        ok = false;
    audio_destroy(mixer);
    return ok;
}

static bool parse_gain(const char *text, float *result) {
    if (!text || !*text)
        return false;
    bool decimal_point = false, digit = false;
    for (const char *p = text; *p; ++p) {
        if (*p >= '0' && *p <= '9')
            digit = true;
        else if (*p == '.' && !decimal_point)
            decimal_point = true;
        else
            return false;
    }
    if (!digit)
        return false;
    errno = 0;
    char *end = nullptr;
    const float n = strtof(text, &end);
    if (errno || *end || !isfinite(n) || n < 0 || n > 1)
        return false;
    *result = n;
    return true;
}
static void usage(const char *program) {
    printf("Usage: %s [--benchmark | --benchmark-spatial | --list | --play] [--dummy] [--device INDEX]\n"
           "       [--master 0..1] [--bus 0..1] [--milliseconds N] [--wav PATH]\n"
           "Default action lists output devices; playback requires explicit --play.\n"
           "--dummy selects SDL's silent dummy backend; --benchmark is offline.\n",
           program);
}

int main(int argc, char **argv) {
    bool dummy = false, play = false, benchmark = false, spatial_benchmark=false, device_specified = false;
    const char *wav = nullptr;
    uint32_t index = 0, duration = 1000;
    float master = 0.35f, bus = 0.6f;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--dummy") == 0)
            dummy = true;
        else if (strcmp(arg, "--play") == 0)
            play = true;
        else if (strcmp(arg, "--list") == 0)
            play = false;
        else if (strcmp(arg, "--benchmark") == 0)
            benchmark = true;
        else if(strcmp(arg,"--benchmark-spatial")==0)
            benchmark=spatial_benchmark=true;
        else if (strcmp(arg, "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(arg, "--device") == 0 && i + 1 < argc &&
                   example::bounded_decimal(argv[++i], UINT32_MAX, &index)) {
            device_specified = true;
        } else if (strcmp(arg, "--master") == 0 && i + 1 < argc && parse_gain(argv[++i], &master)) {
        } else if (strcmp(arg, "--bus") == 0 && i + 1 < argc && parse_gain(argv[++i], &bus)) {
        } else if (strcmp(arg, "--milliseconds") == 0 && i + 1 < argc &&
                   example::bounded_decimal(argv[++i], UINT32_MAX, &duration) && duration) {
        } else if (strcmp(arg, "--wav") == 0 && i + 1 < argc)
            wav = argv[++i];
        else {
            usage(argv[0]);
            return 1;
        }
    }
    if (benchmark) {
        if (play) {
            usage(argv[0]);
            return 1;
        }
        return (spatial_benchmark?bench(128,true)&&bench(512,true)&&bench(2048,true):bench(16)&&bench(64)&&bench(128))?0:1;
    }
    if (dummy && !SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy")) {
        fprintf(stderr, "failed to set dummy driver\n");
        return 1;
    }
    AudioMixer *mixer = audio_create({48000, 2, 4, 256, 8 * 1024 * 1024, 2});
    if (!mixer)
        return 1;
    size_t count = 0;
    bool ok = audio_list_devices(mixer, nullptr, 0, &count);
    uint32_t *ids = nullptr;
    uint32_t selected = 0;
    if (ok && count) {
        ids = static_cast<uint32_t *>(calloc(count, sizeof(*ids)));
        const size_t capacity = count;
        ok = ids && audio_list_devices(mixer, ids, capacity, &count);
        // Refresh count may differ if a device was hotplugged mid-query.
        if (count > capacity)
            count = capacity;
        for (size_t i = 0; ok && i < count; ++i) {
            size_t bytes = 0;
            if (!audio_device_name(mixer, ids[i], nullptr, 0, &bytes)) {
                ok = false;
                break;
            }
            auto *name = static_cast<char *>(malloc(bytes));
            ok = name && audio_device_name(mixer, ids[i], name, bytes, &bytes);
            if (ok)
                printf("[%zu] %s\n", i, name);
            free(name);
        }
    }
    if (ok && device_specified) {
        if (index >= count)
            ok = false;
        else
            selected = ids[index];
    }
    free(ids);
    if (ok && play) {
        const AudioClipId id = wav ? audio_load_wav(mixer, wav) : make_tone(mixer, 44100, 1, 440);
        const AudioClipId ambient = make_tone(mixer, 48000, 2, 220);
        ok = id.generation && ambient.generation && audio_set_master_gain(mixer, master) &&
             audio_set_bus_gain(mixer, 1, bus);
        const AudioVoiceId source =
            ok ? audio_play_spatial(mixer, id, {0.6f, 0, true}, 1, {{-1, 0, 2}, 1, 6}) : AudioVoiceId{};
        const AudioVoiceId background =
            ok ? audio_play_on_bus(mixer, ambient, {0.08f, 0, true}, 0) : AudioVoiceId{};
        ok = source.generation && background.generation && audio_open_device(mixer, selected);
        const Uint64 start = SDL_GetTicks();
        while (ok && SDL_GetTicks() - start < duration) {
            const float t = static_cast<float>(SDL_GetTicks() - start) / duration;
            ok = audio_set_voice_spatial(mixer, source, {{(t * 2 - 1) * 3, 0, 2}, 1, 6});
            SDL_Delay(20);
        }
        AudioBackendStats stats{};
        ok = ok && audio_backend_stats(mixer, &stats) && stats.frames_submitted && !stats.submit_failures;
        if (ok)
            printf("Playback callbacks=%llu, submitted frames=%llu, failures=%llu\n",
                   static_cast<unsigned long long>(stats.callbacks),
                   static_cast<unsigned long long>(stats.frames_submitted),
                   static_cast<unsigned long long>(stats.submit_failures));
        audio_close_device(mixer);
    }
    if (!ok)
        fprintf(stderr, "Audio demo failed: %s\n", SDL_GetError());
    audio_destroy(mixer);
    return ok ? 0 : 1;
}
