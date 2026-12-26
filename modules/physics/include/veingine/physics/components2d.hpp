#pragma once
#include "veingine/physics/body.hpp"
namespace veingine::physics {
struct Vec2 {float x{},y{};};
enum class Shape2D : uint32_t { invalid,box,circle,edge,compound,polygon,chain };
struct Collider2D {
    Shape2D shape{};
    Vec2 dimensions{}; // box half extents; circle radius or edge half length x, y zero; compound, polygon or chain all zero
};
// Native convex polygon vertex budget (Box2D 2.4 maxPolygonVertices).
inline constexpr uint32_t polygon2d_vertex_limit=8;
struct Polygon2D {uint32_t count{};Vec2 vertices[polygon2d_vertex_limit]{};}; // ordered CCW, unused vertices zero
bool polygon2d_valid(const Polygon2D &);
struct Velocity2D {Vec2 linear{};float angular{};};
struct Load2D {Vec2 force{},impulse{};float torque{},angular_impulse{};};
enum class ConstraintKind2D : uint32_t { invalid,distance,revolute };
// Explicit planar local anchors (metres). Distance is a rigid rod with
// authored nonzero length. Revolute uses reference angle and optional
// ordered limits (radians), optional motor speed (rad/s) and torque (N*m).
// Unused fields must be zero; no silent cross-kind fallback.
struct Constraint2D {
    ConstraintKind2D kind{};
    bool collide_connected{},enable_limit{},enable_motor{};
    Vec2 anchor_a{},anchor_b{};
    float length{},reference_angle{},lower_angle{},upper_angle{},motor_speed{},max_motor_torque{};
};
// Native 2D filter contract supports 16 independent category bits.
inline constexpr bool filter2d_valid(uint32_t group,uint32_t mask){return group&&group<=UINT16_MAX&&mask<=UINT16_MAX;}
bool rigid_body2d_valid(const RigidBody2D &);
bool collider2d_valid(const Collider2D &);
bool velocity2d_valid(const Velocity2D &);
bool load2d_valid(const Load2D &);
bool constraint2d_valid(const Constraint2D &);
} // namespace veingine::physics
