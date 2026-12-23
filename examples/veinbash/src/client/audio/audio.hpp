#pragma once
#include "simulation/world/world.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/assets/server.hpp"

namespace veingine::examples::veinbash {
struct MatchRuntime;
struct ClientAudio;
using AudioAudible = bool (*)(void *,float,float);
using AudioFootfallProbe = bool (*)(void *,ecs::EcsEntity,uint32_t *);
using AudioPcmSink = bool (*)(void *,const float *stereo,size_t frames);
struct ClientAudioStats {
    uint64_t footsteps{},path_footsteps{},ground_footsteps{},bridge_footsteps{},extractions{},pickups{},drops{},depletions{},emitted{},dropped{},group_limited{};
    uint64_t mixed_frames{},clipped_samples{}; // offline QA only
    uint64_t zone_searches{},zone_distance_tests{}; // actual closest-cluster work
    float mixed_peak{},frame_rms{},preclip_peak{};
    float environment_gain[2]{}; // aggregate recorded day/night layer gain
    float recorded_rain_gain{},recorded_wind_gain{},recorded_water_gain{};
    uint32_t playing{};
    bool device{};
};
// Load definitions and clips before freezing the shared asset registry.
// On failure the partially initialized output still owns its mixer; always
// destroy the server first, then client_audio_destroy.
bool client_audio_load(ClientAudio **,assets::AssetServer *,const char *config);
bool client_audio_master_percent(ClientAudio *,uint32_t);
uint32_t client_audio_entity_capacity(const ClientAudio *);
// Listener and emitters belong to a separate presentation scene. Only world
// observations are read from authoritative World/Logistics.
bool client_audio_attach(ClientAudio *,const World *,const Logistics *,ecs::EcsWorld *presentation,
                         const scene::SceneComponents &,ecs::EcsEntity camera,bool device,
                         const EconomyDefinitions *economy=nullptr);
bool client_audio_tick(ClientAudio *,uint64_t dt_ns,AudioAudible=nullptr,void *context=nullptr,bool motion_steps=true,const MatchRuntime *match=nullptr);
// After actor visual update: play authored walk marker crossings, with
// measured displacement fallback only for rigid actors lacking a rig.
bool client_audio_footfalls(ClientAudio *,AudioFootfallProbe,void *probe_context,
                           AudioAudible=nullptr,void *context=nullptr);
// Normalized authoritative climate inputs; smoothly update existing loops.
bool client_audio_environment(ClientAudio *,float night,float rain,float wind,double seconds);
// Called after scene hierarchy propagation. Offline mode mixes silently.
bool client_audio_frame(ClientAudio *,double seconds);
// Optional offline QA sink; never called by the playback device. Borrowed
// scratch stereo PCM at the real mix sample rate, valid for callback only.
bool client_audio_capture(ClientAudio *,AudioPcmSink,void *context);
uint32_t client_audio_sample_rate(const ClientAudio *);
ClientAudioStats client_audio_stats(const ClientAudio *);
struct ClientAudioGroupStats {char id[64];float peak_bound,min_scale;uint32_t max_voices;uint64_t limited;};
uint32_t client_audio_group_count(const ClientAudio *);
bool client_audio_group_stats(const ClientAudio *,uint32_t index,ClientAudioGroupStats *);
void client_audio_detach(ClientAudio *);
void client_audio_destroy(ClientAudio *); // after asset server destruction
} // namespace veingine::examples::veinbash
