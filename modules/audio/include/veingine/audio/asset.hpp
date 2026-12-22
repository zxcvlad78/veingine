#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/audio/mixer.hpp"
namespace veingine::audio {
// Native PCM: LE u32 sample rate, channels, frames, then interleaved LE f32.
// Mixer outlives AssetServer. Asset finalize/upload and destroy on control thread.
assets::AssetLoader pcm_asset_loader(AudioMixer *);
// Same mixer-owned AudioClipId payload; WAV CPU decoding is performed by assets.
assets::AssetLoader wav_asset_loader(AudioMixer *);
} // namespace veingine::audio
