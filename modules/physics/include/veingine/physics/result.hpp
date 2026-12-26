#pragma once
#include "veingine/ecs/types.hpp"
namespace veingine::physics {
enum class PhysicsStatus : uint8_t {
    ok,invalid,invalid_body,invalid_transform,capacity,backend_failed,faulted,stale,unsupported,busy,invalid_load,contact_capacity,invalid_constraint,constraint_capacity,invalid_mesh,mesh_capacity,invalid_compound,compound_capacity,conflicting_body,overlap_capacity,invalid_ccd,invalid_polygon,polygon_capacity,invalid_chain,chain_capacity,query_capacity
};
struct PhysicsResult {
    PhysicsStatus status{};
    ecs::EcsEntity entity{}; // actual offending body when there is one
};
const char *physics_status_text(PhysicsStatus);
} // namespace veingine::physics
