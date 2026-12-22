#pragma once

#include "veingine/audio/clip.hpp"
#include <stdint.h>

namespace veingine::audio {

struct AudioVoiceId {
    uint32_t slot, generation;
    uint64_t owner;
};
struct AudioPlay {
    float volume; // [0,1]
    float pan;    // [-1,1], linear balance
    bool loop;
};

AudioVoiceId audio_play(AudioMixer *mixer, AudioClipId clip, const AudioPlay &play);
// Bus indices [0, max_buses); all bus gains start at one.
AudioVoiceId audio_play_on_bus(AudioMixer *mixer, AudioClipId clip, const AudioPlay &play, uint32_t bus);
bool audio_set_voice_bus(AudioMixer *mixer, AudioVoiceId voice, uint32_t bus);
bool audio_stop(AudioMixer *mixer, AudioVoiceId voice);
bool audio_set_voice(AudioMixer *mixer, AudioVoiceId voice, float volume, float pan);
bool audio_is_playing(AudioMixer *mixer, AudioVoiceId voice);

} // namespace veingine::audio
