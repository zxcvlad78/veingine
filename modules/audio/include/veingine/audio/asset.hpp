#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/audio/mixer.hpp"
namespace veingine::audio {
// Native PCM: LE u32 sample rate, channels, frames, then interleaved LE f32.
// Mixer outlives AssetServer. Asset finalize/upload and destroy on control thread.
assets::AssetLoader pcm_asset_loader(AudioMixer *);
size_t pcm_asset_size(uint32_t frames, uint32_t channels);
// Invalid dimensions, sample rate or values leave the output untouched.
// Input PCM and destination bytes must not overlap.
bool pcm_asset_encode(void *output, size_t capacity, const float *samples, uint32_t frames, uint32_t channels,
                      uint32_t rate);
} // namespace veingine::audio
