#include "veingine/audio/asset.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/audio/clip.hpp"
namespace veingine::audio {
namespace {
char payload_type_tag; // process-local type identity shared by both PCM encodings
assets::AssetError decode_native(const assets::AssetInput &in, assets::AssetArena *arena, void *,
                                 void **out) {
    assets::PcmData *data = nullptr;
    const auto status = assets::pcm_decode_native(in, arena, &data);
    if (status.status == assets::ASSET_OK)
        *out = data;
    return status;
}
assets::AssetError decode_wav(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    assets::PcmData *data = nullptr;
    const auto status = assets::pcm_decode_wav(in, arena, &data);
    if (status.status == assets::ASSET_OK)
        *out = data;
    return status;
}
assets::AssetError finalize(const void *p, assets::AssetArena *arena, void *opaque, void **out) {
    auto *m = static_cast<AudioMixer *>(opaque);
    if (!m)
        return {assets::ASSET_FINALIZE, 0};
    const auto &d = *static_cast<const assets::PcmData *>(p);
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
    return {decode_native, finalize, destroy, m, &payload_type_tag};
}
assets::AssetLoader wav_asset_loader(AudioMixer *m) {
    return {decode_wav, finalize, destroy, m, &payload_type_tag};
}
} // namespace veingine::audio
