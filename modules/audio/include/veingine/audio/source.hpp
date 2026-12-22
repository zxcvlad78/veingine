#pragma once
#include "veingine/assets/types.hpp"
#include "veingine/audio/spatial.hpp"
#include "veingine/scene/transform.hpp"
namespace veingine::audio {
struct AudioSource {
    assets::AssetHandle clip;
    float volume = 1, pan{};
    float reference_distance{}, max_distance{};
    uint32_t bus{}, revision{}; // increment revision to replay/restart
    bool requested{}, loop{}, spatial{};
};
enum class Playback : uint8_t { Idle, Playing, Finished, Rejected };
// System-owned runtime state; read-only to applications.
struct AudioPlayback {
    audio::AudioVoiceId voice;
    audio::AudioClipId clip;
    uint32_t revision, binding;
    bool started, loop;
    Playback status;
};
struct Listener {}; // registered as zero-size tag
struct AudioComponents {
    scene::SceneComponents scene;
    ecs::EcsComponent source, playback, listener;
};
ecs::EcsStatus audio_register_components(ecs::EcsWorld *, const scene::SceneComponents &, AudioComponents *);
} // namespace veingine::audio
