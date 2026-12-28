#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/audio/mixer.hpp"
#include "veingine/audio/source.hpp"
namespace veingine::audio {
struct AudioSystem;
struct AudioStats {
    uint32_t playing, rejected;
    size_t allocated_bytes;
};
// One control-thread system per world/mixer. World, mixer and server must
// outlive it; clip_type must be registered with pcm_asset_loader for this mixer.
AudioSystem *audio_system_create(ecs::EcsWorld *, audio::AudioMixer *, AudioComponents, uint32_t max_voices,
                                 const assets::AssetServer *, assets::AssetTypeId clip_type);
void audio_system_destroy(AudioSystem *);
AudioStats audio_system_stats(const AudioSystem *);
// Optional listener entity (generation zero retains the mixer's current listener).
// Update after hierarchy propagation. Validate all requested authored controls
// before changing playback or listener; malformed gains, buses, spatial
// parameters or listener reject the complete tick. Unavailable valid assets or
// voice capacity remain per-source rejection. Retire disappeared sources.
bool audio_system_update(AudioSystem *, ecs::EcsEntity listener);
} // namespace veingine::audio
