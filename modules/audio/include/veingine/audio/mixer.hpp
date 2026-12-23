#pragma once

#include <stddef.h>
#include <stdint.h>

namespace veingine::audio {

struct AudioMixer;
struct AudioConfig {
    uint32_t sample_rate;
    uint32_t max_clips;
    uint32_t max_voices;
    uint32_t scratch_frames;
    size_t max_pcm_bytes;
    uint32_t max_buses = 1; // bus 0 preserves legacy playback
    uint32_t gain_ramp_frames = 0; // optional dezipper on existing voice coefficient changes
};

// A single control thread owns the mixer. The SDL playback callback is the
// only concurrent reader/writer; control functions synchronize with it.
// Output is interleaved stereo float PCM at config.sample_rate.
AudioMixer *audio_create(const AudioConfig &config);
void audio_destroy(AudioMixer *mixer);
// Single control-thread transaction: the device callback sees either the
// previous or complete new listener/source state, never an intermediate mix.
// Only mixer control APIs (not device lifecycle) may run inside this scope.
bool audio_begin_update(AudioMixer *);
void audio_end_update(AudioMixer *);
// Bus indices [0, max_buses); all bus gains and master start at one.
bool audio_set_master_gain(AudioMixer *mixer, float gain);
bool audio_set_bus_gain(AudioMixer *mixer, uint32_t bus, float gain);
// Optional conservative per-bus peak bound before master gain. Zero disables
// it (legacy behavior). Uses actual decoded clip peaks and current positional
// gains, with immediate safe reduction and time-based release, not sample
// compression. Budget in normalized PCM units; release_seconds > 0.
bool audio_set_bus_peak_budget(AudioMixer *,uint32_t bus,float budget,float release_seconds);
struct AudioBusMixStats {float predicted_peak,scale;uint32_t voices;};
struct AudioMixStats {uint64_t mixed_frames,clipped_samples;float preclip_peak;};
bool audio_bus_mix_stats(AudioMixer *,uint32_t bus,AudioBusMixStats *);
bool audio_mix_stats(AudioMixer *,AudioMixStats *);

// Allocation-free offline mixing; unavailable while a playback device is open.
bool audio_mix(AudioMixer *mixer, float *stereo, size_t frames);

} // namespace veingine::audio
