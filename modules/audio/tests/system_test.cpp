#include "veingine/assets/binary.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/audio/asset.hpp"
#include "veingine/audio/system.hpp"
#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
using namespace veingine::audio;
using namespace veingine::scene;
using namespace veingine::ecs;
namespace assets = veingine::assets;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Audio ECS: %s\n", label);
        exit(1);
    }
}
int main() {
    auto *small=ecs_create({2,6,4});SceneComponents small_scene{};
    check(small&&scene_register(small,&small_scene)==ECS_OK,"small world");
    const auto before=ecs_stats(small);AudioComponents unchanged{};unchanged.listener=77;
    check(audio_register_components(small,small_scene,&unchanged)==ECS_LIMIT&&unchanged.listener==77&&
          ecs_stats(small).components==before.components&&ecs_stats(small).allocated_bytes==before.allocated_bytes,
          "atomic audio component bundle exhaustion");
    ecs_destroy(small);
    auto *w = ecs_create({12, 16, 16});
    SceneComponents scene{};
    AudioComponents ids{};
    auto *m = audio_create({48000, 4, 4, 64, 1024, 2});
    auto *other = audio_create({48000, 4, 4, 64, 1024, 2});
    auto *h = hierarchy_create(12);
    check(w && m && other && h && scene_register(w, &scene) == ECS_OK &&
              audio_register_components(w, scene, &ids) == ECS_OK,
          "create");
    // Forged scene IDs previously allowed ecs_require to copy a larger
    // component descriptor from the stack-sized Transform identity.
    SceneComponents forged_scene = scene;
    EcsComponent oversized{};
    check(ecs_register(w, {sizeof(Transform) + sizeof(Transform), alignof(Transform), ECS_ARCHETYPE},
                       &oversized) == ECS_OK,
          "oversized impostor component");
    forged_scene.local = oversized;
    const auto before_bad_register = ecs_stats(w);
    AudioComponents bad_registration{};
    check(audio_register_components(w, forged_scene, &bad_registration) == ECS_INVALID &&
              ecs_stats(w).components == before_bad_register.components,
          "reject mismatched scene layout before dependency copy/register");
    const float samples[]{.5f, .5f, .5f, .5f};
    auto clip = audio_load_pcm(m, samples, 4, 1, 48000);
    auto foreign = audio_load_pcm(other, samples, 4, 1, 48000);
    check(clip.generation && foreign.generation && !audio_play(m, foreign, {1, 0, false}).generation,
          "foreign clip rejected");
    auto voice = audio_play(m, clip, {1, 0, true});
    auto other_voice = audio_play(other, foreign, {1, 0, true});
    check(voice.generation && other_voice.generation && !audio_stop(m, other_voice) && audio_stop(m, voice),
          "foreign voice rejected");
    check(audio_unload(m, clip), "unload owner test clip");
    auto *server = assets::asset_server_create({nullptr, 8, 3, 4, 1, 128, 4096, 65536, 256});
    assets::AssetTypeId clip_type{};
    assets::AssetHandle pcm_handle{};
    uint8_t bytes[12 + sizeof(samples)]{};
    uint8_t untouched[sizeof(bytes)]{};
    memset(bytes, 0x7a, sizeof(bytes));
    memset(untouched, 0x7a, sizeof(untouched));
    const float invalid_pcm[]{.5f, NAN, .5f, .5f};
    check(!assets::pcm_asset_encode(bytes, sizeof(bytes), samples, 4, 1, UINT32_MAX) &&
              !assets::pcm_asset_encode(bytes, sizeof(bytes), invalid_pcm, 4, 1, 48000) &&
              !memcmp(bytes, untouched, sizeof(bytes)),
          "PCM encoder rejects invalid rate/sample without partial writes");
    check(server && assets::asset_register(server, pcm_asset_loader(m), &clip_type) == assets::ASSET_OK &&
              assets::pcm_asset_encode(bytes, sizeof(bytes), samples, 4, 1, 48000) &&
              assets::asset_request_memory(server, clip_type, "test/pcm", 0, bytes, sizeof(bytes),
                                           &pcm_handle) == assets::ASSET_OK,
          "asset source");
    for (unsigned i = 0; i < 2000 && !assets::asset_get(server, pcm_handle, clip_type); ++i) {
        assets::asset_pump(server, 4);
        usleep(1000);
    }
    check(assets::asset_get(server, pcm_handle, clip_type), "loaded PCM");
    const uint8_t wave[]{'R', 'I', 'F', 'F', 40,  0,   0,   0,   'W',  'A',  'V', 'E', 'f', 'm',  't', ' ',
                         16,  0,   0,   0,   1,   0,   1,   0,   0x80, 0xbb, 0,   0,   0,   0x77, 1,   0,
                         2,   0,   16,  0,   'd', 'a', 't', 'a', 4,    0,    0,   0,   0,   0x80, 0,   0x40};
    assets::AssetTypeId wave_type{};
    assets::AssetHandle wave_handle{};
    check(assets::asset_register(server, wav_asset_loader(m), &wave_type) == assets::ASSET_OK &&
              assets::asset_request_memory(server, wave_type, "test/wav", 0, wave, sizeof(wave),
                                           &wave_handle) == assets::ASSET_OK,
          "worker WAV asset request");
    for (unsigned i = 0; i < 2000 && !assets::asset_get(server, wave_handle, wave_type); ++i) {
        assets::asset_pump(server, 4);
        usleep(1000);
    }
    auto *wave_clip = static_cast<const AudioClipId *>(assets::asset_get(server, wave_handle, wave_type));
    check(wave_clip && audio_play(m, *wave_clip, {1, 0, false}).generation, "finalized WAV mixer clip");
    float wave_pcm[4]{};
    check(audio_mix(m, wave_pcm, 2) && fabsf(wave_pcm[0] + 1) < .001f && fabsf(wave_pcm[2] - .5f) < .001f &&
              assets::asset_release(server, wave_handle) == assets::ASSET_OK,
          "WAV samples and unload through asset server");
    // Handcrafted invalid rate must fail on the worker, before mixer upload.
    uint8_t bad_bytes[sizeof(bytes)];
    memcpy(bad_bytes, bytes, sizeof(bytes));
    assets::write_u32_le(bad_bytes, UINT32_MAX);
    assets::AssetHandle bad_handle{};
    check(assets::asset_request_memory(server, clip_type, "test/invalid-pcm", 0, bad_bytes, sizeof(bad_bytes),
                                       &bad_handle) == assets::ASSET_OK,
          "request malformed rate");
    bool malformed_rejected = false;
    for (unsigned i = 0; i < 2000; ++i) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, bad_handle, &info) == assets::ASSET_OK, "malformed info");
        if (!info.pending) {
            malformed_rejected =
                info.state == assets::ASSET_FAILED && info.error.status == assets::ASSET_DECODE;
            break;
        }
        usleep(1000);
    }
    check(malformed_rejected && assets::asset_release(server, bad_handle) == assets::ASSET_OK,
          "malformed PCM rejected before finalize");
    EcsEntity listener{}, source{};
    check(ecs_spawn(w, {&ids.listener, 1}, &listener) == ECS_OK &&
              ecs_spawn(w, {&ids.source, 1}, &source) == ECS_OK,
          "required transforms");
    AudioSource a{};
    a.clip = pcm_handle;
    a.requested = true;
    a.loop = true;
    a.spatial = true;
    a.reference_distance = 1;
    a.max_distance = 5;
    check(ecs_set(w, source, ids.source, &a) == ECS_OK, "set audio source");
    auto *t = static_cast<Transform *>(ecs_get(w, source, scene.local));
    t->translation = {2, 0, 0};
    AudioComponents wrong = ids;
    wrong.playback = scene.local;
    check(!audio_system_create(w, m, wrong, 4, server, clip_type),
          "reject aliased/mismatched playback layout");
    wrong = ids;
    wrong.scene.global = oversized;
    check(!audio_system_create(w, m, wrong, 4, server, clip_type), "reject invalid global transform layout");
    assets::AssetTypeId wrong_type{};
    auto wrong_loader = pcm_asset_loader(m);
    wrong_loader.type_tag = nullptr;
    check(assets::asset_register(server, wrong_loader, &wrong_type) == assets::ASSET_OK &&
              !audio_system_create(w, m, ids, 4, server, wrong_type),
          "reject incompatible resident asset type");
    // PCM and WAV share the same resident type token, but the handle is
    // owned by the mixer used by the loader. A mismatched ECS system must
    // fail at creation, not silently reject every later source.
    check(assets::asset_type_matches(server, clip_type, pcm_asset_loader(other).type_tag) &&
              !assets::asset_type_matches_context(server, clip_type, pcm_asset_loader(other).type_tag, other) &&
              !audio_system_create(w, other, ids, 4, server, clip_type) &&
              !audio_system_create(w, other, ids, 4, server, wave_type),
          "reject same-schema PCM/WAV assets owned by another mixer");
    audio_destroy(other);
    auto *s = audio_system_create(w, m, ids, 4, server, clip_type);
    check(s, "system");
    check(hierarchy_update(h,w,scene)==HIERARCHY_OK,"spatial hierarchy");
#ifdef VEINGINE_ECS_CHECK_ACCESS
    const EcsAccess access[]{{scene.global,EcsAccessMode::Read},{ids.source,EcsAccessMode::Read},
        {ids.playback,EcsAccessMode::Write},{ids.listener,EcsAccessMode::Read}};
    EcsAccessScope scope{};
    check(ecs_lock_structure(w)&&ecs_access_begin(&scope,w,access,4),"minimal audio declarations");
    check(audio_system_update(s,listener)&&ecs_access_end(&scope),"audio reads source/global and writes playback only");
    ecs_unlock_structure(w);
#else
    check(audio_system_update(s,listener),"spatial update");
#endif
    float pcm[16]{};
    check(audio_mix(m, pcm, 8) && fabsf(pcm[0]) < .001f && pcm[1] > .1f, "right pan follows ECS source");
    t->translation = {-2, 0, 0};
    check(hierarchy_update(h, w, scene) == HIERARCHY_OK && audio_system_update(s, listener) &&
              audio_mix(m, pcm, 8) && pcm[0] > .1f && fabsf(pcm[1]) < .001f,
          "left after transform");
    const float prior = pcm[0], softer[]{.25f, .25f, .25f, .25f};
    // A replacement needs a free mixer slot until old resident destruction.
    // Exhaust capacity to force finalize failure while the old voice is active.
    AudioClipId fillers[3]{};
    for (auto &id : fillers) {
        id = audio_load_pcm(m, samples, 4, 1, 48000);
        check(id.generation, "reserve clip slot");
    }
    const auto old_clip = *static_cast<const AudioClipId *>(assets::asset_get(server, pcm_handle, clip_type));
    check(assets::pcm_asset_encode(bytes, sizeof(bytes), softer, 4, 1, 48000) &&
              assets::asset_reload_memory(server, pcm_handle, bytes, sizeof(bytes)) == assets::ASSET_OK,
          "reload with no spare mixer slot");
    bool reload_failed = false;
    for (unsigned i = 0; i < 2000; ++i) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, pcm_handle, &info) == assets::ASSET_OK, "failed reload info");
        if (!info.pending) {
            reload_failed = info.state == assets::ASSET_READY && info.revision == 1 &&
                            info.error.status == assets::ASSET_FINALIZE;
            break;
        }
        usleep(1000);
    }
    check(reload_failed && audio_system_update(s, listener) && audio_mix(m, pcm, 8) &&
              fabsf(pcm[0] - prior) < .005f && audio_system_stats(s).playing == 1,
          "failed reload preserves old mixer clip and active voice");
    for (auto id : fillers)
        check(audio_unload(m, id), "release reserved slot");
    check(assets::pcm_asset_encode(bytes, sizeof(bytes), softer, 4, 1, 48000) &&
              assets::asset_reload_memory(server, pcm_handle, bytes, sizeof(bytes)) == assets::ASSET_OK,
          "reload PCM");
    for (unsigned i = 0; i < 2000; ++i) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, pcm_handle, &info) == assets::ASSET_OK, "info");
        if (!info.pending) {
            check(info.revision == 2 && info.error.status == assets::ASSET_OK, "new clip revision");
            break;
        }
        usleep(1000);
    }
    check(audio_system_update(s, listener) && audio_mix(m, pcm, 8) && fabsf(pcm[0] - prior * .5f) < .005f &&
              audio_system_stats(s).playing == 1,
          "same ECS handle follows replaced PCM");
    check(!audio_play(m, old_clip, {1, 0, true}).generation,
          "successful reload invalidates retired mixer clip handle");

    check(ecs_remove(w, source, ids.source) == ECS_OK && audio_system_update(s, listener) &&
              audio_mix(m, pcm, 8) && pcm[0] == 0 && pcm[1] == 0 && audio_system_stats(s).playing == 0,
          "remove stops voice");
    a.spatial = false;
    a.loop = false;
    check(ecs_add(w, source, ids.source, &a) == ECS_OK && audio_system_update(s, listener) &&
              audio_mix(m, pcm, 8) && pcm[0] > .1f,
          "one-shot");
    check(audio_system_update(s, listener) && audio_mix(m, pcm, 8) && pcm[0] == 0, "no implicit replay");
    ++a.revision;
    check(ecs_set(w, source, ids.source, &a) == ECS_OK && audio_system_update(s, listener) &&
              audio_mix(m, pcm, 1) && pcm[0] > .1f,
          "explicit restart");
    check(ecs_despawn(w, source) == ECS_OK && audio_system_update(s, listener) && audio_mix(m, pcm, 8) &&
              pcm[0] == 0,
          "despawn stops voice");
    EcsEntity retired{};
    a.loop = true;
    check(ecs_spawn(w, {&ids.source, 1}, &retired) == ECS_OK &&
              ecs_set(w, retired, ids.source, &a) == ECS_OK && audio_system_update(s, listener) &&
              audio_mix(m, pcm, 1) && pcm[0] > .1f,
          "start voice before asset release");
    check(assets::asset_release(server, pcm_handle) == assets::ASSET_OK && audio_system_update(s, listener) &&
              audio_mix(m, pcm, 8) && pcm[0] == 0 && pcm[1] == 0 && audio_system_stats(s).playing == 0 &&
              audio_system_stats(s).rejected == 1,
          "asset release retires bound voice");
    audio_system_destroy(s);
    assets::asset_server_destroy(server);
    hierarchy_destroy(h);
    ecs_destroy(w);
    audio_destroy(m);
    puts("ECS audio passed");
}
