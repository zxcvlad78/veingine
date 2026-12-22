#include "veingine/audio_ecs/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::audio_ecs;
using namespace veingine::audio;
using namespace veingine::scene;
using namespace veingine::ecs;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Audio ECS: %s\n", label);
        exit(1);
    }
}
int main() {
    auto *w = ecs_create({12, 16, 16});
    SceneComponents scene{};
    AudioComponents ids{};
    auto *m = audio_create({48000, 4, 4, 64, 1024, 2});
    auto *other = audio_create({48000, 4, 4, 64, 1024, 2});
    auto *h = hierarchy_create(12);
    check(w && m && other && h && scene_register(w, &scene) == ECS_OK &&
              audio_ecs_register(w, scene, &ids) == ECS_OK,
          "create");
    const float samples[]{.5f, .5f, .5f, .5f};
    auto clip = audio_load_pcm(m, samples, 4, 1, 48000);
    auto foreign = audio_load_pcm(other, samples, 4, 1, 48000);
    check(clip.generation && foreign.generation && !audio_play(m, foreign, {1, 0, false}).generation,
          "foreign clip rejected");
    auto voice = audio_play(m, clip, {1, 0, true});
    auto other_voice = audio_play(other, foreign, {1, 0, true});
    check(voice.generation && other_voice.generation && !audio_stop(m, other_voice) && audio_stop(m, voice),
          "foreign voice rejected");
    audio_destroy(other);
    EcsEntity listener{}, source{};
    check(ecs_spawn(w, {&ids.listener, 1}, &listener) == ECS_OK &&
              ecs_spawn(w, {&ids.source, 1}, &source) == ECS_OK,
          "required transforms");
    AudioSource a{};
    a.clip = clip;
    a.requested = true;
    a.loop = true;
    a.spatial = true;
    a.reference_distance = 1;
    a.max_distance = 5;
    check(ecs_set(w, source, ids.source, &a) == ECS_OK, "set audio source");
    auto *t = static_cast<Transform *>(ecs_get(w, source, scene.local));
    t->translation = {2, 0, 0};
    auto *s = audio_system_create(w, m, ids, 4);
    check(s, "system");
    check(hierarchy_update(h, w, scene) == HIERARCHY_OK && audio_system_update(s, listener),
          "spatial update");
    float pcm[16]{};
    check(audio_mix(m, pcm, 8) && fabsf(pcm[0]) < .001f && pcm[1] > .1f, "right pan follows ECS source");
    t->translation = {-2, 0, 0};
    check(hierarchy_update(h, w, scene) == HIERARCHY_OK && audio_system_update(s, listener) &&
              audio_mix(m, pcm, 8) && pcm[0] > .1f && fabsf(pcm[1]) < .001f,
          "left after transform");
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
    audio_system_destroy(s);
    hierarchy_destroy(h);
    ecs_destroy(w);
    audio_destroy(m);
    puts("ECS audio passed");
}
