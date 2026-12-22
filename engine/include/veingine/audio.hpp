#pragma once

#include <stddef.h>
#include <stdint.h>

namespace veingine {

struct AudioMixer;
struct AudioClipId { uint32_t slot, generation; };
struct AudioVoiceId { uint32_t slot, generation; };
struct AudioConfig {
    uint32_t sample_rate;
    uint32_t max_clips;
    uint32_t max_voices;
    uint32_t scratch_frames;
    size_t max_pcm_bytes;
};
struct AudioPlay {
    float volume; // [0,1]
    float pan;    // [-1,1], linear balance
    bool loop;
};
struct AudioBackendStats {
    uint64_t callbacks;
    uint64_t frames_submitted;
    uint64_t submit_failures;
};

// A single control thread owns the mixer. The SDL playback callback is the
// only concurrent reader/writer; control functions synchronize with it.
// Output is interleaved stereo float PCM at config.sample_rate.
AudioMixer* audio_create(const AudioConfig& config);
void audio_destroy(AudioMixer* mixer);
// Copies mono/stereo float PCM. Samples must be finite and in [-1,1].
// Zero generation denotes an invalid handle. Stale handles are rejected.
AudioClipId audio_load_pcm(AudioMixer* mixer, const float* samples,
                           uint32_t frames, uint32_t channels, uint32_t sample_rate);
AudioClipId audio_load_wav(AudioMixer* mixer, const char* path);
// Unloading invalidates the clip and stops all its voices.
bool audio_unload(AudioMixer* mixer, AudioClipId clip);
AudioVoiceId audio_play(AudioMixer* mixer, AudioClipId clip, const AudioPlay& play);
bool audio_stop(AudioMixer* mixer, AudioVoiceId voice);
bool audio_set_voice(AudioMixer* mixer, AudioVoiceId voice, float volume, float pan);
bool audio_is_playing(AudioMixer* mixer, AudioVoiceId voice);
// Allocation-free offline mixing; unavailable while a playback device is open.
bool audio_mix(AudioMixer* mixer, float* stereo, size_t frames);
// Opens the default playback device using SDL's device stream. SDL must not
// be globally quit while the mixer is alive. open/close manage a subsystem ref.
bool audio_open_device(AudioMixer* mixer);
void audio_close_device(AudioMixer* mixer);
bool audio_backend_stats(AudioMixer* mixer, AudioBackendStats* stats);

} // namespace veingine
