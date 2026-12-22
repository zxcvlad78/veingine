#pragma once
#include "veingine/audio/mixer.hpp"
#include "veingine/audio_ecs/source.hpp"
namespace veingine::audio_ecs {
struct AudioSystem;
struct AudioStats {
    uint32_t playing, rejected;
    size_t allocated_bytes;
};
// One control-thread system per world/mixer; both must outlive it.
AudioSystem *audio_system_create(ecs::EcsWorld *, audio::AudioMixer *, AudioComponents, uint32_t max_voices);
void audio_system_destroy(AudioSystem *);
AudioStats audio_system_stats(const AudioSystem *);
// Optional listener entity (generation zero retains the mixer's current listener).
// Update after hierarchy propagation. Retire voices if source/handle disappears.
bool audio_system_update(AudioSystem *, ecs::EcsEntity listener);
} // namespace veingine::audio_ecs
