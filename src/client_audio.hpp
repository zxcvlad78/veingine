#pragma once
#include "base.hpp"
#include <veingine/audio.hpp>
namespace rts::client {
enum class SoundEvent { panel, order, count };
inline constexpr size_t sound_event_count = static_cast<size_t>(SoundEvent::count);
struct ClientAudio {
    veingine::AudioMixer *mixer{};
    veingine::AudioClipId clips[sound_event_count]{};
    float gains[sound_event_count]{};
    float *probe{};
    size_t probe_frames{};
    unsigned audible_events[sound_event_count]{};
    bool offline{};
};
void audio_init(ClientAudio &, const char *root, const char *profile, bool offline);
void audio_dispose(ClientAudio &);
void audio_event(ClientAudio &, SoundEvent);
} // namespace rts::client
