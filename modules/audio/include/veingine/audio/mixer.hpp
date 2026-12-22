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
};

// A single control thread owns the mixer. The SDL playback callback is the
// only concurrent reader/writer; control functions synchronize with it.
// Output is interleaved stereo float PCM at config.sample_rate.
AudioMixer *audio_create(const AudioConfig &config);
void audio_destroy(AudioMixer *mixer);
// Bus indices [0, max_buses); all bus gains and master start at one.
bool audio_set_master_gain(AudioMixer *mixer, float gain);
bool audio_set_bus_gain(AudioMixer *mixer, uint32_t bus, float gain);
// Allocation-free offline mixing; unavailable while a playback device is open.
bool audio_mix(AudioMixer *mixer, float *stereo, size_t frames);

} // namespace veingine::audio
