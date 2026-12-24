#pragma once
#include "simulation/match/match.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// Portable placement intent, not a local ECS entity, ownership claim or
// inventory edit. The command identifies one of the two placement capabilities.
struct PortablePlacementRequest {char key[64],prefab[128];float x,z;};
extern const schema::Schema portable_placement_schema;
bool match_place_portable(MatchRuntime *,ecs::EcsEntity trusted_owner,const PortablePlacementRequest &);
}
