#pragma once

#include <stddef.h>
#include <stdint.h>

namespace veingine::audio {

struct AudioMixer;
struct AudioBackendStats {
    uint64_t callbacks;
    uint64_t frames_submitted;
    uint64_t submit_failures;
    uint32_t device_sample_rate,device_buffer_frames; // SDL device format/period, not end-to-end hardware latency
};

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

} // namespace veingine::audio
