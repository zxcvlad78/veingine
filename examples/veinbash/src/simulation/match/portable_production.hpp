#pragma once
#include "simulation/match/match.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
struct PortableProductionRequest {char key[64];uint64_t building;char choice[128];};
extern const schema::Schema portable_production_schema;
bool match_production_portable(MatchRuntime *,ecs::EcsEntity trusted_owner,const PortableProductionRequest &);
}
