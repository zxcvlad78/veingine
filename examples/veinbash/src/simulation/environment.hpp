#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/ecs/types.hpp"
#include "veingine/schema/schema.hpp"
#include "content/rain_settings.hpp"

namespace veingine::examples::veinbash {
// All light values are RGB multipliers of the authored client baseline.
// Sight affects gameplay, not just render fog; both weather and time contribute.
struct EnvironmentTone {
    float direct[3],ambient[3],sky[3],ground[3],fog_color[3],clear[3];
    float fog_density,sight;
};
struct DayKey {
    double phase; // fraction of day, strictly increasing; first must be 0
    float azimuth,elevation,night; // radians, +Z sun/moon direction; sun remains above ground for lighting
    EnvironmentTone tone;
};
struct WeatherProfile {
    char name[64];
    uint32_t weight;
    uint64_t duration_min_ns,duration_max_ns;
    EnvironmentTone tone;
    float wind,rain; // normalized, wind scales authored maximum vegetation displacement
};
// A map climate changes only the authored frequency and duration of existing
// weather profiles, not their visual/audio identity or the checkpoint fields.
struct WeatherTiming {
    uint32_t weight;
    uint64_t duration_min_ns,duration_max_ns;
};
struct MapClimate {
    uint32_t generation_version,weather_count;
    const WeatherTiming *timings;
};
struct EnvironmentConfig {
    const DayKey *day_keys;
    const WeatherProfile *weather;
    uint32_t day_count,weather_count,initial_weather,sight_steps;
    uint64_t day_duration_ns,transition_ns,seed;
    double initial_phase;
    float wind_direction[2]; // world XZ, normalized at sampling
    RainSettings rain_fx;
    const MapClimate *climates{};
    uint32_t climate_count{};
};
struct EnvironmentSample {
    double phase;
    float sun_direction[3];
    EnvironmentTone tone;
    float wind,wind_direction[2],rain,night;
    uint32_t weather_from,weather_to;
    float weather_mix;
};
struct EnvironmentState {
    uint64_t day_time_ns,weather_age_ns,weather_duration_ns,rng;
    uint32_t weather_from,weather_to;
    EnvironmentSample sample;
};
struct EnvironmentRuntime {
    ecs::EcsWorld *world{};
    const EnvironmentConfig *config{};
    ecs::EcsComponent component{};
    ecs::EcsEntity entity{};
    uint64_t minimum_duration_ns{};
    const MapClimate *climate{};
};
bool environment_config_valid(const EnvironmentConfig &);
assets::AssetLoader environment_config_loader();
// Immutable validated config must outlive world/runtime. One authoritative ECS
// singleton. No allocation, asset queries or structural mutation on fixed ticks.
// A matching authored climate opts into map-derived seed; absent climates
// retain the legacy exact authored seed and schedule. Version zero is authored.
bool environment_create(EnvironmentRuntime *,ecs::EcsWorld *,const EnvironmentConfig *,
                        uint32_t generation_version=0,uint32_t map_seed=0);
bool environment_tick(EnvironmentRuntime &,uint64_t step_ns);
// Shared schema projects only the six durable scalar fields of the actual
// authoritative ECS component. EnvironmentSample is derived, never encoded.
// Weather ordinals refer to the exact immutable authored sequence: caller
// must verify its resolved session/source fingerprint before restoring.
// Save/resume uses current RNG state, not the initial authored/session seed.
extern const schema::Schema environment_checkpoint_schema;
bool environment_checkpoint_capture(const EnvironmentRuntime &,EnvironmentState *out);
// Unpublished candidate only, compatible immutable configuration. Reject
// malformed clocks/profile ordinals transactionally; recompute sample from
// authored configuration instead of trusting a supplied derived sample.
bool environment_checkpoint_restore(EnvironmentRuntime &,const EnvironmentState &);
const EnvironmentSample *environment_sample(const EnvironmentRuntime &);
// Current visible sample only: no durable RNG, weather clocks or future state.
extern const schema::Schema environment_sample_schema;
bool environment_sample_valid(const EnvironmentSample &);

// Convert +Z to the sampled direction without renderer dependency. The output
// quaternion is unit length, suitable for the existing directional light entity.
bool environment_light_rotation(const EnvironmentSample &,float out[4]);
}
