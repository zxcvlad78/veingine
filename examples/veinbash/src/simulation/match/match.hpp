#pragma once
#include "simulation/actors/actors.hpp"
#include "simulation/environment.hpp"
#include "simulation/economy/recruitment.hpp"
#include "simulation/orders.hpp"
#include "simulation/world/fog.hpp"
namespace veingine::examples::veinbash {
// Match setup is independent of the viewing player. Positions are metres;
// initial placement policy is authored per player, not inferred from client.
struct MatchPlayerDef {const char *id,*start;bool place_at_start;};
struct MatchSpawnDef {
    const char *prefab;uint32_t player;
    float x,z,body_scale{};
    uint64_t appearance_seed{},appearance_code{UINT64_MAX};
};
struct MatchConfig {
    WorldConfig world;ActorRuntimeConfig actors;InventoryConfig inventory;jobs::JobConfig jobs;
    size_t economy_bytes,fog_bytes,order_bytes;
    uint32_t construction_limit,pending_orders;uint64_t step_ns;
    const MatchPlayerDef *players;uint32_t player_count;
    const MatchSpawnDef *spawns;uint32_t spawn_count;
};
struct MatchPlayer {ecs::EcsEntity entity;const StartSite *start;char id[128];};
// Observation-only action snapshot, captured before queued orders can replace
// underlying tasks; never used to determine authoritative outcomes.
struct MatchActorFrame {
    ecs::EcsEntity actor,construction_site,deposit,storage,combat_target;
    uint64_t logistics_elapsed,combat_elapsed;LogisticsCommit commit;
    uint32_t deposit_index,resource;LogisticsPhase logistics_phase;
    bool logistics_active,combat_striking;
};
struct MatchObservation {size_t max_bytes{};}; // zero disables snapshot
struct MatchRuntime {
    World world{};EconomyDefinitions economy{};EnvironmentRuntime environment{};
    Actors *actors{};Logistics *logistics{};Construction *construction{};Combat *combat{};
    Orders *orders{};Recruitment *recruitment{};Fog *fog{};jobs::JobPool jobs{};
    MatchPlayer *players{};uint32_t *owner_index{};ecs::EcsEntity *initial_entities{};
    uint32_t player_count{},initial_count{};uint64_t step_ns{},tick{};bool failed{};
    MatchActorFrame *frames{};uint32_t *frame_index{};uint32_t frame_count{},frame_capacity{};
    uint64_t dropped_frames{};
};
// Allocated at a stable address: systems borrow World and EconomyDefinitions.
// Never copy/move a live match. Content/config assets must remain immutable and
// live until destroy. Input deployment arrays may be released after creation.
MatchRuntime *match_create(const Content *,const EconomyContent *,const EnvironmentConfig *,
                           const MatchConfig &,MatchObservation={},char *error=nullptr,size_t error_capacity=0);
void match_destroy(MatchRuntime *);
// One fixed authored interval independent of observer availability. Internal
// simulation failure stops further ticks; observation failure never does.
bool match_tick(MatchRuntime *);
bool match_player_index(const MatchRuntime &,ecs::EcsEntity owner,uint32_t *out);
bool match_visible(const MatchRuntime &,ecs::EcsEntity owner,float x,float z);
bool match_target_visible(void *context,ecs::EcsEntity owner,ecs::EcsEntity target);
OrderResult match_issue(MatchRuntime *,ecs::EcsEntity owner,const ecs::EcsEntity *,uint32_t count,OrderCommand,bool append);
PlacementStatus match_check_placement(const MatchRuntime &,ecs::EcsEntity owner,uint32_t definition,float x,float z,bool headquarters);
PlacementStatus match_place_headquarters(MatchRuntime *,ecs::EcsEntity owner,float x,float z,ecs::EcsEntity *out);
ConstructionStatus match_place_site(MatchRuntime *,ecs::EcsEntity owner,uint32_t definition,float x,float z,ecs::EcsEntity *out);
// Borrowed until next tick. Null means no active/committed action this tick.
const MatchActorFrame *match_actor_frame(const MatchRuntime &,ecs::EcsEntity);
// Read-only reconstruction of observed action fields, not authority.
bool match_observed_logistics(const MatchRuntime *,const Logistics *,ecs::EcsEntity,LogisticsTask *);
bool match_observed_combat(const MatchRuntime *,const Combat *,ecs::EcsEntity,CombatTask *);
}
