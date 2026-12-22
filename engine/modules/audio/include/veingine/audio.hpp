#pragma once

#include <stddef.h>
#include <stdint.h>

namespace veingine {

struct AudioMixer;
struct AudioClipId {
    uint32_t slot, generation;
};
struct AudioVoiceId {
    uint32_t slot, generation;
};
struct AudioConfig {
    uint32_t sample_rate;
    uint32_t max_clips;
    uint32_t max_voices;
    uint32_t scratch_frames;
    size_t max_pcm_bytes;
    uint32_t max_buses = 1; // bus 0 preserves legacy playback
};
struct AudioPlay {
    float volume; // [0,1]
    float pan;    // [-1,1], linear balance
    bool loop;
};
struct AudioVec3 {
    float x, y, z;
};
struct AudioListener {
    AudioVec3 position;
    AudioVec3 right; // normalized internally; nonzero finite vector required
};
struct AudioSpatial {
    AudioVec3 position;
    float reference_distance; // full gain inside this distance
    float max_distance;       // zero gain at and beyond this distance
};
struct AudioBackendStats {
    uint64_t callbacks;
    uint64_t frames_submitted;
    uint64_t submit_failures;
};

// A single control thread owns the mixer. The SDL playback callback is the
// only concurrent reader/writer; control functions synchronize with it.
// Output is interleaved stereo float PCM at config.sample_rate.
AudioMixer *audio_create(const AudioConfig &config);
void audio_destroy(AudioMixer *mixer);
// Copies mono/stereo float PCM. Samples must be finite and in [-1,1].
// Zero generation denotes an invalid handle. Stale handles are rejected.
AudioClipId audio_load_pcm(AudioMixer *mixer, const float *samples, uint32_t frames, uint32_t channels,
                           uint32_t sample_rate);
// Little-endian RIFF/WAVE PCM8/16/24/32 or float32, mono/stereo; validates
// decoded size against remaining PCM budget before allocation. Compressed WAV,
// RF64 and big-endian RIFX require offline conversion to a supported format.
AudioClipId audio_load_wav(AudioMixer *mixer, const char *path);
// Unloading invalidates the clip and stops all its voices.
bool audio_unload(AudioMixer *mixer, AudioClipId clip);
AudioVoiceId audio_play(AudioMixer *mixer, AudioClipId clip, const AudioPlay &play);
// Bus indices [0, max_buses); all bus gains and master start at one.
AudioVoiceId audio_play_on_bus(AudioMixer *mixer, AudioClipId clip, const AudioPlay &play, uint32_t bus);
// A spatial voice is a point source; stereo PCM is downmixed to mono.
// Listener has origin and +X right by default. Manual pan offsets spatial pan.
AudioVoiceId audio_play_spatial(AudioMixer *mixer, AudioClipId clip, const AudioPlay &play, uint32_t bus,
                                const AudioSpatial &source);
bool audio_set_master_gain(AudioMixer *mixer, float gain);
bool audio_set_bus_gain(AudioMixer *mixer, uint32_t bus, float gain);
bool audio_set_voice_bus(AudioMixer *mixer, AudioVoiceId voice, uint32_t bus);
bool audio_set_listener(AudioMixer *mixer, const AudioListener &listener);
bool audio_set_voice_spatial(AudioMixer *mixer, AudioVoiceId voice, const AudioSpatial &source);
bool audio_clear_voice_spatial(AudioMixer *mixer, AudioVoiceId voice);
bool audio_stop(AudioMixer *mixer, AudioVoiceId voice);
bool audio_set_voice(AudioMixer *mixer, AudioVoiceId voice, float volume, float pan);
bool audio_is_playing(AudioMixer *mixer, AudioVoiceId voice);
// Allocation-free offline mixing; unavailable while a playback device is open.
bool audio_mix(AudioMixer *mixer, float *stereo, size_t frames);
// Enumerates current playback device IDs, writing up to capacity elements;
// count receives total available; nullptr/0 enables a size query. IDs are
// session-local and can become stale on hardware removal. Name query returns
// required bytes including NUL, or copies a complete name if capacity suffices.
// Enumeration initializes playback but does not open a device.
bool audio_list_devices(AudioMixer *mixer, uint32_t *ids, size_t capacity, size_t *count);
bool audio_device_name(AudioMixer *mixer, uint32_t id, char *name, size_t capacity, size_t *required);
// Device id 0 selects the default. SDL subsystem reference is retained until
// audio_destroy to preserve device IDs across enumeration/close/reopen.
// SDL must not be globally quit while the mixer is alive.
bool audio_open_device(AudioMixer *mixer);
bool audio_open_device(AudioMixer *mixer, uint32_t id);
void audio_close_device(AudioMixer *mixer);
bool audio_backend_stats(AudioMixer *mixer, AudioBackendStats *stats);

} // namespace veingine
