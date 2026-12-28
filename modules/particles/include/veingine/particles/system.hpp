#pragma once
#include "veingine/particles/components.hpp"
namespace veingine::particles {
struct System;
struct Config {
    uint32_t max_emitters,max_particles;
    uint64_t fixed_step_ns;
};
struct Stats {
    uint32_t live,spawned,expired,invalid;
    uint64_t dropped;
    size_t scratch_bytes;
};
// One presentation-world owner. Reserves native particle archetype and
// bounded scratch once. World owns all entities and outlives the system;
// destroying the system does not despawn unrelated or particle entities.
System *create(ecs::EcsWorld *,const scene::SceneComponents &,const Components &,Config);
void destroy(System *);
Stats stats(const System *);
// Call once per configured fixed tick, after hierarchy_update. Newborns are
// at the emitter position, age zero, at the end of the tick. Existing rows
// advance once. Disabled emitter phase/sequence pause; dropped births still
// advance sequence. Old particles survive emitter removal. Owner structural
// phase only; invalid authored emitters reject before any particle mutation,
// invalid runtime particle rows retire rather than reach rendering.
// On unexpected structural failure no new entities are partially spawned.
ecs::EcsStatus tick(System *);
} // namespace veingine::particles
