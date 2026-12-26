#pragma once
#include "veingine/physics/body.hpp"
namespace veingine::physics {
struct Vec2 {float x{},y{};};
enum class Shape2D : uint32_t { invalid,box,circle };
struct Collider2D {
    Shape2D shape{};
    Vec2 dimensions{}; // box half extents; circle radius x, y zero
};
struct Velocity2D {Vec2 linear{};float angular{};};
struct Load2D {Vec2 force{},impulse{};float torque{},angular_impulse{};};
// Native 2D filter contract supports 16 independent category bits.
inline constexpr bool filter2d_valid(uint32_t group,uint32_t mask){return group&&group<=UINT16_MAX&&mask<=UINT16_MAX;}
bool rigid_body2d_valid(const RigidBody2D &);
bool collider2d_valid(const Collider2D &);
bool velocity2d_valid(const Velocity2D &);
bool load2d_valid(const Load2D &);
} // namespace veingine::physics
