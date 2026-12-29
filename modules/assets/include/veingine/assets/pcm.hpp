#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::assets {
// Backend-independent, interleaved mono/stereo float PCM in [-1,1].
struct PcmData {
    uint32_t frames, channels, rate;
    const float *samples;
};
// Native format: LE u32 rate, channels, frames, followed by LE f32 samples.
// Invalid dimensions/values leave output unchanged; input/output disjoint.
size_t pcm_asset_size(uint32_t frames, uint32_t channels);
bool pcm_asset_encode(void *output, size_t capacity, const float *samples, uint32_t frames, uint32_t channels,
                      uint32_t rate);
AssetError pcm_decode_native(const AssetInput &, AssetArena *, PcmData **out);
// Little-endian RIFF/WAVE PCM8/16/24/32 or float32 mono/stereo. Extensible
// channel masks: unspecified, FC mono, FL/FR stereo. Rejects other encodings.
AssetError pcm_decode_wav(const AssetInput &, AssetArena *, PcmData **out);
// Shared CPU resource loader; native and WAV encodings publish the same PcmData payload tag.
enum class PcmEncoding {native,wav};
const void *pcm_source_type_tag();
AssetLoader pcm_source_loader(PcmEncoding);
// Trusted direct-path utility (not AssetServer's confined file requests).
// Reads a regular file, validates decoded bytes before allocating exactly one
// heap PCM buffer. Caller initializes out{}; on success owns samples and must
// call pcm_free_file or explicitly transfer ownership to another subsystem.
// Native read, detectable snapshot change, or close failure reports ASSET_IO;
// any failure leaves the caller output unchanged.
AssetError pcm_read_wav_file(const char *path, size_t max_pcm_bytes, PcmData *out);
void pcm_free_file(PcmData *);
} // namespace veingine::assets
