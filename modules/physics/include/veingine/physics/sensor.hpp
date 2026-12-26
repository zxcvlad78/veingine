#pragma once
#include "veingine/ecs/types.hpp"
namespace veingine::physics {
enum class SensorRayMode : uint8_t { exclude,include,only };
inline constexpr bool sensor_ray_valid(SensorRayMode mode){
    return mode==SensorRayMode::exclude||mode==SensorRayMode::include||mode==SensorRayMode::only;
}
inline constexpr bool sensor_ray_matches(SensorRayMode mode,bool sensor){
    return mode==SensorRayMode::include||(sensor?mode==SensorRayMode::only:mode==SensorRayMode::exclude);
}
// Native slot pair only, never a fabricated contact manifold.
struct BackendOverlap {uint32_t a{},b{};};
using BackendOverlapVisitor=bool (*)(void *,const BackendOverlap &);
struct PhysicsOverlap {ecs::EcsEntity a{},b{};bool sensor_a{},sensor_b{};};
using PhysicsOverlapVisitor=bool (*)(void *,const PhysicsOverlap &);
} // namespace veingine::physics
