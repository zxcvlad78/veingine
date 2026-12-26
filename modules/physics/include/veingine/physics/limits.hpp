#pragma once
namespace veingine::physics {
// Author supplied operating bounds, in the same SI units as components.
// Validate inputs/outputs before the solver and before ECS publication.
struct PhysicsLimits3D {
    float max_position{},min_extent{},max_extent{},min_mass{},max_mass{};
    float max_linear_speed{},max_angular_speed{},max_acceleration{},max_friction{};
    // Explicit magnitude budgets (0 disables that load channel).
    float max_force{},max_torque{},max_impulse{},max_angular_impulse{};
};
using PhysicsLimits=PhysicsLimits3D;
using PhysicsLimits2D=PhysicsLimits3D;
} // namespace veingine::physics
