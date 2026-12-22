#pragma once

#include <stdint.h>

namespace veingine::audio {

struct AudioMixer;
struct AudioClipId {
    uint32_t slot, generation;
    uint64_t owner;
};

// Copies mono/stereo float PCM. Samples must be finite and in [-1,1].
// Zero generation denotes an invalid handle. Stale and foreign mixer handles are rejected.
AudioClipId audio_load_pcm(AudioMixer *mixer, const float *samples, uint32_t frames, uint32_t channels,
                           uint32_t sample_rate);
// Little-endian RIFF/WAVE PCM8/16/24/32 or float32, mono/stereo; validates
// decoded size against remaining PCM budget before allocation. Extensible
// channel masks: zero (unspecified), front center for mono, front L/R for
// stereo; other speaker arrangements are rejected. Compressed WAV,
// RF64 and big-endian RIFX require offline conversion to a supported format.
AudioClipId audio_load_wav(AudioMixer *mixer, const char *path);
// Unloading invalidates the clip and stops all its voices.
bool audio_unload(AudioMixer *mixer, AudioClipId clip);

} // namespace veingine::audio
