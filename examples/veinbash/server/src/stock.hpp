#pragma once
#include "simulation/match/match.hpp"
namespace veingine::examples::veinbash::server {
// One actual aggregate quantity from the ledger, not inferred from a prefab
// or replicated enemy count. No owner is accepted from a remote request.
struct StockRequest {uint64_t authority_fingerprint,building;char resource[128];};
struct StockReply {uint64_t tick,quantity;};
struct StockSummary {uint64_t units;double mass_kg;uint32_t stacks;};
const schema::Schema &stock_summary_schema();
// Owner-only query. Every denial is deliberately indistinguishable externally.
bool stock_query(const MatchRuntime &,ecs::EcsEntity owner,uint64_t authority,const StockRequest &,StockReply *);
bool stock_summary(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity building,StockSummary *);
}
