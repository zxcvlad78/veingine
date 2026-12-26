#pragma once
#include "veingine/physics/physics.hpp"
namespace veingine::examples {
// Actual settled sphere body set; one local query per selected target and
// optional repeated all-body selection. Reuse caller's timing workspace.
bool verify_volume_probes(physics::PhysicsWorld *,ecs::EcsWorld *,const scene::SceneComponents &,
    const ecs::EcsEntity *targets,uint32_t local_count,uint32_t broad_repeats,uint32_t bodies,
    float radius,float extent,uint64_t *samples);
}
