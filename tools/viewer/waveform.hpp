#pragma once
#include "preview.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/graphics/texture.hpp"
namespace veingine::tools::viewer {
inline constexpr uint32_t waveform_width=768,waveform_height=256,waveform_max_channels=2;
struct WaveformBin {float min,max;};
struct WaveformMeta {uint32_t frames{},rate{},channels{};float peak{};};
struct WaveformEnvelope {WaveformMeta meta{};WaveformBin bins[waveform_max_channels][waveform_width]{};};
// Actual per-channel min/max in contiguous time bins. Short clips reuse the closest
// sample for empty-width bins. No gain normalization, smoothing or synthesis.
bool waveform_reduce(const assets::PcmData &,WaveformEnvelope *);
// Bounded raster of the measured envelope, actual absolute [-1,1] scale.
bool waveform_raster(const WaveformEnvelope &,uint8_t *rgba,size_t bytes);
struct WaveformTexture {graphics::Texture texture{};WaveformMeta meta{};};
// Worker decodes via shared PCM source loader, reduces/rasterizes, owner uploads
// only bounded image. PCM/staging not resident after finalize.
assets::AssetLoader waveform_asset_loader(assets::PcmEncoding);
bool waveform_register(assets::AssetServer *,assets::PcmEncoding,PreviewType *);
}
