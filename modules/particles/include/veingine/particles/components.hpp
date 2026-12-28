#pragma once
#include "veingine/scene/transform.hpp"

namespace veingine::particles {
// World-space presentation data; particles do not participate in gameplay physics.
struct Motion {scene::Vec3 position, velocity, acceleration;};
struct Lifetime {uint64_t remaining_ns,total_ns;};
struct Visual {
    float width,height,rotation,spin,growth;
    float uv[4],color[4];
    float fade_in,fade_out; // fractions of total lifetime, each in [0,1]
};
// Authored spawn template. Velocity range is in world units/second; the
// emitter's current GlobalTransform supplies the world-space source position.
struct Emitter {
    uint64_t interval_ns,lifetime_ns,seed;
    scene::Vec3 velocity_min,velocity_max,acceleration;
    Visual visual;
    bool enabled;
};
struct EmitterState {
    uint64_t phase_ns,sequence;
};
struct Components {
    ecs::EcsComponent emitter,state,motion,lifetime,visual;
};
inline constexpr uint32_t component_count=uint32_t(sizeof(Components)/sizeof(ecs::EcsComponent));
ecs::EcsStatus register_components(ecs::EcsWorld *,const scene::SceneComponents &,Components *);
bool components_valid(const ecs::EcsWorld *,const Components &);
bool visual_valid(const Visual &);
bool emitter_valid(const Emitter &);
// Exact authored opacity envelope, zero for an expired/invalid lifetime.
float opacity(const Visual &,const Lifetime &);
} // namespace veingine::particles
