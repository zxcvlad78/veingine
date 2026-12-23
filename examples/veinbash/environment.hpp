#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/ecs/types.hpp"
#include "client_weather_fx_settings.hpp"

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
struct EnvironmentConfig {
    const DayKey *day_keys;
    const WeatherProfile *weather;
    uint32_t day_count,weather_count,initial_weather,sight_steps;
    uint64_t day_duration_ns,transition_ns,seed;
    double initial_phase;
    float wind_direction[2]; // world XZ, normalized at sampling
    RainSettings rain_fx;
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
};
bool environment_config_valid(const EnvironmentConfig &);
assets::AssetLoader environment_config_loader();
// Immutable validated config must outlive world/runtime. One authoritative ECS
// singleton. No allocation, asset queries or structural mutation on fixed ticks.
bool environment_create(EnvironmentRuntime *,ecs::EcsWorld *,const EnvironmentConfig *);
bool environment_tick(EnvironmentRuntime &,uint64_t step_ns);
const EnvironmentSample *environment_sample(const EnvironmentRuntime &);
// Convert +Z to the sampled direction without renderer dependency. The output
// quaternion is unit length, suitable for the existing directional light entity.
bool environment_light_rotation(const EnvironmentSample &,float out[4]);
}
