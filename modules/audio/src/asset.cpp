#include "veingine/audio/asset.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/audio/clip.hpp"
#include <limits.h>
#include <math.h>
namespace veingine::audio {
size_t pcm_asset_size(uint32_t frames, uint32_t channels) {
    if (!frames || (channels != 1 && channels != 2) ||
        size_t(frames) > (SIZE_MAX - 12) / (size_t(channels) * 4))
        return 0;
    return 12 + size_t(frames) * channels * 4;
}
bool pcm_asset_encode(void *output, size_t capacity, const float *samples, uint32_t frames, uint32_t channels,
                      uint32_t rate) {
    size_t bytes = pcm_asset_size(frames, channels);
    if (!bytes || capacity < bytes || !output || !samples || !rate || rate > INT_MAX)
        return false;
    const size_t count = size_t(frames) * channels;
    for (size_t i = 0; i < count; ++i)
        if (!isfinite(samples[i]) || samples[i] < -1 || samples[i] > 1)
            return false;
    auto *p = static_cast<uint8_t *>(output);
    assets::write_u32_le(p, rate);
    assets::write_u32_le(p + 4, channels);
    assets::write_u32_le(p + 8, frames);
    p += 12;
    for (size_t i = 0; i < count; ++i) {
        assets::write_f32_le(p, samples[i]);
        p += 4;
    }
    return true;
}
namespace {
char payload_type_tag; // process-local type identity
struct Decoded {
    uint32_t frames, channels, rate;
    const float *samples;
};
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    if (in.size < 12 || !in.bytes)
        return {assets::ASSET_DECODE, 0};
    uint32_t rate = assets::read_u32_le(in.bytes), channels = assets::read_u32_le(in.bytes + 4),
             frames = assets::read_u32_le(in.bytes + 8);
    if (!rate || rate > INT_MAX || pcm_asset_size(frames, channels) != in.size)
        return {assets::ASSET_DECODE, 0};
    auto *d = static_cast<Decoded *>(assets::asset_allocate(arena, sizeof(Decoded), alignof(Decoded)));
    if (!d)
        return {assets::asset_allocation_status(arena), 0};
    auto *samples = static_cast<float *>(assets::asset_allocate(arena, in.size - 12, alignof(float)));
    if (!samples)
        return {assets::asset_allocation_status(arena), 0};
    const uint8_t *p = in.bytes + 12;
    for (size_t i = 0; i < size_t(frames) * channels; ++i) {
        float v = assets::read_f32_le(p);
        p += 4;
        if (!isfinite(v) || v < -1 || v > 1)
            return {assets::ASSET_DECODE, 0};
        samples[i] = v;
    }
    *d = {frames, channels, rate, samples};
    *out = d;
    return {assets::ASSET_OK, 0};
}
assets::AssetError finalize(const void *p, assets::AssetArena *arena, void *opaque, void **out) {
    auto *m = static_cast<AudioMixer *>(opaque);
    if (!m)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const Decoded *>(p);
    auto *clip =
        static_cast<AudioClipId *>(assets::asset_allocate(arena, sizeof(AudioClipId), alignof(AudioClipId)));
    if (!clip)
        return {assets::asset_allocation_status(arena), 0};
    *clip = audio_load_pcm(m, d.samples, d.frames, d.channels, d.rate);
    *out = clip;
    return {clip->generation ? assets::ASSET_OK : assets::ASSET_FINALIZE, 0};
}
void destroy(void *p, void *opaque) {
    auto clip = *static_cast<AudioClipId *>(p);
    if (clip.generation)
        audio_unload(static_cast<AudioMixer *>(opaque), clip);
}
} // namespace
assets::AssetLoader pcm_asset_loader(AudioMixer *m) {
    return {decode, finalize, destroy, m, &payload_type_tag};
}
} // namespace veingine::audio
