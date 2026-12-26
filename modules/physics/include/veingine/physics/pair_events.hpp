#pragma once
#include "veingine/ecs/types.hpp"
namespace veingine::physics {
// One event per generation-qualified unordered body pair, not per manifold
// point. Canonical order (index, generation); end can refer to removed entities.
enum class ContactPhase : uint8_t { begin,persist,end };
struct PhysicsContactEvent3D {
    ecs::EcsEntity a{},b{};
    ContactPhase phase{};
};
using PhysicsContactEventVisitor=bool (*)(void *,const PhysicsContactEvent3D &);
// Identical event values for contact/overlap histories. Separate visitor APIs
// distinguish solid contact pairs from non-response sensor overlap pairs.
using PhysicsContactEvent2D=PhysicsContactEvent3D;
using PhysicsOverlapEvent2D=PhysicsContactEvent3D;
using PhysicsContactEventVisitor2D=PhysicsContactEventVisitor;
using PhysicsOverlapEventVisitor2D=PhysicsContactEventVisitor;
} // namespace veingine::physics
