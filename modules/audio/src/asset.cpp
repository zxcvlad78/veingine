#include "veingine/audio/asset.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/audio/clip.hpp"
namespace veingine::audio {
namespace {
char payload_type_tag; // process-local type identity shared by both PCM encodings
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
assets::AssetLoader mixer_loader(AudioMixer *m,assets::PcmEncoding encoding){
    auto loader=assets::pcm_source_loader(encoding);
    loader.finalize=finalize;loader.destroy=destroy;loader.user=m;loader.type_tag=&payload_type_tag;return loader;
}
} // namespace
assets::AssetLoader pcm_asset_loader(AudioMixer *m) {return mixer_loader(m,assets::PcmEncoding::native);}
assets::AssetLoader wav_asset_loader(AudioMixer *m) {return mixer_loader(m,assets::PcmEncoding::wav);}
} // namespace veingine::audio
