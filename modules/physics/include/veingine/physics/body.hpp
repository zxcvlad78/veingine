#pragma once
#include <stdint.h>
namespace veingine::physics {
// Keep the existing 3D nominal types for native C++ API/ABI compatibility;
// dimensional component IDs, not duplicated physical properties, select authority.
enum class Motion3D : uint32_t { invalid, static_body, dynamic_body, kinematic_body };
using Motion=Motion3D;
using Motion2D=Motion3D;
struct RigidBody3D {
    Motion3D motion{};
    float mass{},friction{},restitution{},linear_damping{},angular_damping{};
    uint32_t group{},mask{};
};
using RigidBody=RigidBody3D;
using RigidBody2D=RigidBody3D;
bool rigid_body_valid(const RigidBody &);
} // namespace veingine::physics
