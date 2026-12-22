#pragma once

#include "veingine/audio/voice.hpp"
#include <stdint.h>

namespace veingine::audio {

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

// A spatial voice is a point source; stereo PCM is downmixed to mono.
// Listener has origin and +X right by default. Manual pan offsets spatial pan.
AudioVoiceId audio_play_spatial(AudioMixer *mixer, AudioClipId clip, const AudioPlay &play, uint32_t bus,
                                const AudioSpatial &source);
bool audio_set_listener(AudioMixer *mixer, const AudioListener &listener);
bool audio_set_voice_spatial(AudioMixer *mixer, AudioVoiceId voice, const AudioSpatial &source);
// Update all control parameters under one backend lock; null source = nonspatial.
bool audio_update_voice(AudioMixer *, AudioVoiceId, float volume, float pan, uint32_t bus,
                        const AudioSpatial *source);
bool audio_clear_voice_spatial(AudioMixer *mixer, AudioVoiceId voice);

} // namespace veingine::audio
