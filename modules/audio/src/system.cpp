#include "veingine/audio/system.hpp"
#include "veingine/audio/asset.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "control_validation.hpp"
#include <math.h>
#include <stdlib.h>
namespace veingine::audio {
static bool valid_components(const ecs::EcsWorld *w, const AudioComponents &ids) {
    const ecs::EcsComponent types[]{ids.scene.local, ids.scene.global, ids.scene.parent, ids.scene.visibility,
                                    ids.source,      ids.playback,     ids.listener};
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i)
        for (size_t j = 0; j < i; ++j)
            if (types[i] == types[j])
                return false;
    return scene::scene_components_valid(w, ids.scene) &&
           ecs::ecs_component_matches(w, ids.source,
                                      {sizeof(AudioSource), alignof(AudioSource), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.playback,
                                      {sizeof(AudioPlayback), alignof(AudioPlayback), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.listener, {0, 1, ecs::ECS_ARCHETYPE});
}
ecs::EcsStatus audio_register_components(ecs::EcsWorld *w, const scene::SceneComponents &scene,
                                         AudioComponents *out) {
    if (!w || !out || !scene::scene_components_valid(w, scene))
        return ecs::ECS_INVALID;
    const ecs::EcsComponentDesc descs[]{{sizeof(AudioSource),alignof(AudioSource),ecs::ECS_ARCHETYPE},
                                       {sizeof(AudioPlayback),alignof(AudioPlayback),ecs::ECS_ARCHETYPE},
                                       {0,1,ecs::ECS_ARCHETYPE}};
    const scene::Transform identity{};
    const ecs::EcsBundleRequirement reqs[]{{0,1,true,nullptr},{0,scene.local,false,&identity},
                                          {2,scene.local,false,&identity}};
    ecs::EcsComponent registered[sizeof(descs)/sizeof(*descs)]{};
    const auto status=ecs::ecs_register_bundle(w,descs,sizeof(descs)/sizeof(*descs),reqs,sizeof(reqs)/sizeof(*reqs),registered);
    if(status==ecs::ECS_OK)*out={scene,registered[0],registered[1],registered[2]};
    return status;
}
struct Binding {
    ecs::EcsEntity entity;
    audio::AudioVoiceId voice;
};
struct AudioSystem {
    ecs::EcsWorld *world;
    audio::AudioMixer *mixer;
    AudioComponents ids;
    const assets::AssetServer *assets;
    assets::AssetTypeId clip_type;
    Binding *bindings;
    uint32_t max, count, rejected;
    audio::AudioListener listener;
    bool has_listener;
};
static bool same(audio::AudioClipId a, audio::AudioClipId b) {
    return a.slot == b.slot && a.generation == b.generation && a.owner == b.owner;
}
static bool same(audio::AudioVoiceId a, audio::AudioVoiceId b) {
    return a.slot == b.slot && a.generation == b.generation && a.owner == b.owner;
}
static bool same(audio::AudioVec3 a, audio::AudioVec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
static AudioPlayback *playback(AudioSystem *s, ecs::EcsEntity e) {
    return static_cast<AudioPlayback *>(ecs::ecs_get(s->world, e, s->ids.playback));
}
AudioSystem *audio_system_create(ecs::EcsWorld *w, audio::AudioMixer *m, AudioComponents ids, uint32_t max,
                                 const assets::AssetServer *server, assets::AssetTypeId clip_type) {
    if (!w || !m || !server || !assets::asset_type_matches_context(server, clip_type, pcm_asset_loader(m).type_tag, m) ||
        !max || !valid_components(w, ids) || size_t(max) > (SIZE_MAX - sizeof(AudioSystem)) / sizeof(Binding))
        return nullptr;
    auto *s = static_cast<AudioSystem *>(calloc(1, sizeof(AudioSystem)));
    if (!s)
        return nullptr;
    s->world = w;
    s->mixer = m;
    s->ids = ids;
    s->assets = server;
    s->clip_type = clip_type;
    s->max = max;
    s->bindings = static_cast<Binding *>(malloc(size_t(max) * sizeof(Binding)));
    if (!s->bindings) {
        free(s);
        return nullptr;
    }
    return s;
}
static void erase(AudioSystem *s, uint32_t i, bool stop) {
    const auto old = s->bindings[i];
    if (stop)
        audio::audio_stop(s->mixer, old.voice);
    if (auto *p = playback(s, old.entity); p && same(p->voice, old.voice)) {
        p->voice = {};
        p->binding = 0;
        p->status = stop ? Playback::Idle : Playback::Finished;
        if (stop)
            p->started = false;
    }
    --s->count;
    if (i != s->count) {
        s->bindings[i] = s->bindings[s->count];
        if (auto *p = playback(s, s->bindings[i].entity); p && same(p->voice, s->bindings[i].voice))
            p->binding = i + 1;
    }
}
void audio_system_destroy(AudioSystem *s) {
    if (!s)
        return;
    while (s->count)
        erase(s, s->count - 1, true);
    free(s->bindings);
    free(s);
}
AudioStats audio_system_stats(const AudioSystem *s) {
    return s ? AudioStats{s->count, s->rejected, sizeof(AudioSystem) + s->max * sizeof(Binding)}
             : AudioStats{};
}
static bool matches(const AudioSource &a, const AudioPlayback &p, audio::AudioClipId clip) {
    return same(clip, p.clip) && a.revision == p.revision && a.loop == p.loop;
}
static audio::AudioVec3 vec(scene::Vec3 v) { return {v.x, v.y, v.z}; }
struct SourceColumns {
    const AudioSource *sources{};
    AudioPlayback *states{};
    const scene::GlobalTransform *transforms{};
};
static bool source_columns(ecs::EcsBatch &batch,const AudioComponents &ids,SourceColumns *out){
    size_t as{},ps{},gs{};
    const auto *sources=static_cast<const AudioSource *>(ecs::ecs_batch_column_const(&batch,ids.source,&as));
    auto *states=static_cast<AudioPlayback *>(ecs::ecs_batch_column(&batch,ids.playback,&ps));
    const auto *transforms=static_cast<const scene::GlobalTransform *>(ecs::ecs_batch_column_const(&batch,ids.scene.global,&gs));
    if(!sources||!states||!transforms||as!=sizeof(AudioSource)||ps!=sizeof(AudioPlayback)||gs!=sizeof(scene::GlobalTransform))return false;
    *out={sources,states,transforms};return true;
}
static bool preflight(AudioSystem *s,ecs::EcsEntity listener,AudioListener *out){
    auto *w=s->world;const auto &ids=s->ids;
    if(listener.generation){
        const auto *g=static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(w,listener,ids.scene.global));
        if(!g||!ecs::ecs_has(w,listener,ids.listener)||!scene::matrix_affine(g->matrix))return false;
        *out={vec(scene::transform_point(g->matrix,{0,0,0})),vec(scene::transform_vector(g->matrix,{1,0,0}))};
        if(!detail::valid_listener(*out))return false;
    }
    const auto buses=detail::bus_capacity(s->mixer);
    ecs::EcsQuery q{};if(ecs::ecs_query_begin(w,{&ids.source,1},{},&q)!=ecs::ECS_OK)return false;
    ecs::EcsBatch batch{};ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&q,&batch))==ecs::ECS_OK){
        SourceColumns cols{};if(!source_columns(batch,ids,&cols))return false;
        for(uint32_t i=0;i<batch.count;++i){
            const auto &a=cols.sources[i];if(!a.requested)continue;
            if(!detail::valid_gain(a.volume,a.pan)||a.bus>=buses)return false;
            if(a.spatial&&(!scene::matrix_affine(cols.transforms[i].matrix)||
                !detail::valid_distance(a.reference_distance,a.max_distance)))return false;
        }
    }
    return status==ecs::ECS_END;
}
static bool update(AudioSystem *s, const AudioListener *l) {
    auto *w=s->world;const auto &ids=s->ids;
    if(l&&(!s->has_listener||!same(l->position,s->listener.position)||!same(l->right,s->listener.right))){
        if(!audio::audio_set_listener(s->mixer,*l))return false;
        s->listener=*l;s->has_listener=true;
    }
    for (uint32_t i = 0; i < s->count;) {
        const auto b = s->bindings[i];
        const auto *a = static_cast<const AudioSource *>(ecs::ecs_get_const(w, b.entity, ids.source));
        const auto *p = playback(s, b.entity);
        if(!a||!p||!a->requested||!same(p->voice,b.voice)){erase(s,i,true);continue;}
        const auto *clip=static_cast<const audio::AudioClipId *>(assets::asset_get(s->assets,a->clip,s->clip_type));
        if(!clip||!clip->generation||!matches(*a,*p,*clip))
            erase(s, i, true);
        else if (!audio::audio_is_playing(s->mixer, b.voice))
            erase(s, i, false);
        else
            ++i;
    }
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(w, {&ids.source, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    s->rejected = 0;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        SourceColumns cols{};if(!source_columns(batch,ids,&cols))return false;
        for (uint32_t i = 0; i < batch.count; ++i) {
            const auto &a = cols.sources[i];
            auto &p = cols.states[i];
            if (!a.requested) {
                p = {};
                continue;
            }
            // The retirement pass verified this exact live binding and its
            // resident clip/revision. Owner-thread AssetServer and ECS are
            // unchanged between these passes; no duplicate ready lookup.
            const bool retained=p.binding&&p.binding<=s->count&&
                s->bindings[p.binding-1].entity==batch.entities[i]&&same(s->bindings[p.binding-1].voice,p.voice);
            const auto *clip=retained?&p.clip:
                static_cast<const audio::AudioClipId *>(assets::asset_get(s->assets,a.clip,s->clip_type));
            if (!clip || !clip->generation) {
                p.status = Playback::Rejected;
                ++s->rejected;
                continue;
            }
            if (!retained&&!matches(a, p, *clip)) {
                p = {};
                p.clip = *clip;
                p.revision = a.revision;
                p.loop = a.loop;
            }
            audio::AudioSpatial spatial{};
            if(a.spatial)spatial={vec(scene::transform_point(cols.transforms[i].matrix,{0,0,0})),a.reference_distance,a.max_distance};
            if (p.binding) {
                if (!audio::audio_update_voice(s->mixer, p.voice, a.volume, a.pan, a.bus,
                                               a.spatial ? &spatial : nullptr) &&
                    audio::audio_is_playing(s->mixer, p.voice))
                    return false;
                continue;
            }
            if (p.started)
                continue; // completed one-shot, no implicit replay
            if (s->count < s->max) {
                const audio::AudioPlay play{a.volume, a.pan, a.loop};
                auto voice = a.spatial ? audio::audio_play_spatial(s->mixer, *clip, play, a.bus, spatial)
                                       : audio::audio_play_on_bus(s->mixer, *clip, play, a.bus);
                if (voice.generation) {
                    s->bindings[s->count++] = {batch.entities[i], voice};
                    p.voice = voice;
                    p.binding = s->count;
                    p.started = true;
                    p.status = Playback::Playing;
                    continue;
                }
            }
            p.status = Playback::Rejected;
            ++s->rejected;
        }
    }
    return status == ecs::ECS_END;
}
bool audio_system_update(AudioSystem *s,ecs::EcsEntity listener){
    AudioListener value{};
    // Authored data validation is read-only and outside the callback lock.
    // Once locked, the control owner publishes only a fully valid request.
    if(!s||!preflight(s,listener,&value)||!audio_begin_update(s->mixer))return false;
    const bool ok=update(s,listener.generation?&value:nullptr);
    audio_end_update(s->mixer);return ok;
}
} // namespace veingine::audio
