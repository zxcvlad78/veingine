#pragma once
#include "simulation/world/placement_snap.hpp"
#include "simulation/actors/actors.hpp"
#include "simulation/environment.hpp"
#include "simulation/economy/recruitment.hpp"
#include "simulation/orders.hpp"
#include "simulation/world/fog.hpp"
#include "content/anatomy.hpp"
#include "content/damage.hpp"
#include "content/armor.hpp"
#include "content/stain_content.hpp"
#include "content/mobility.hpp"
namespace veingine::examples::veinbash {
// Match setup is independent of the viewing player. Positions are metres;
// initial placement policy is authored per player, not inferred from client.
struct MatchPlayerDef {const char *id,*start;bool place_at_start;};
struct MatchSpawnDef {
    const char *prefab;uint32_t player;
    float x,z,body_scale{};
    uint64_t appearance_seed{},appearance_code{UINT64_MAX};
    const MatchAppearanceChoice *appearance{};uint32_t appearance_count{};
};
// Explicit initial supplies already present in an authored player HQ.
// Legacy container-only authoring retains its original restriction.
struct MatchInitialInstance {const char *resource;uint32_t player,count;bool require_container{};};
struct MatchConfig {
    WorldConfig world;ActorRuntimeConfig actors;InventoryConfig inventory;jobs::JobConfig jobs;
    size_t economy_bytes,fog_bytes,order_bytes;
    uint32_t construction_limit,pending_orders;uint64_t step_ns;
    const MatchPlayerDef *players;uint32_t player_count;
    const MatchSpawnDef *spawns;uint32_t spawn_count;
    const AppearanceLayout *appearances{};uint32_t appearance_count{};
    float corpse_loot_range{}; // metres between actual actor and corpse centers; zero disables loot
    AnatomyConfig anatomy{};
    DamageCatalog damage{};StainContent stains{};ArmorConfig armor{};
    LocomotionConfig locomotion{};
    const MatchInitialInstance *initial_instances{};uint32_t initial_instance_count{};
    float ground_item_reach{}; // actual metres, zero means ground commands disabled
};
struct MatchPlayer {ecs::EcsEntity entity;const StartSite *start;char id[128];};
// Observation-only action snapshot, captured before queued orders can replace
// underlying tasks; never used to determine authoritative outcomes.
struct MatchActorFrame {
    ecs::EcsEntity actor,construction_site,deposit,storage,combat_target;
    uint64_t logistics_elapsed,combat_elapsed,combat_hits;LogisticsCommit commit;
    uint32_t deposit_index,resource;LogisticsPhase logistics_phase;
    bool logistics_active,combat_striking;
};
struct MatchObservation {size_t max_bytes{};}; // zero disables snapshot
struct StainRuntime;
struct MatchRuntime {
    World world{};EconomyDefinitions economy{};EnvironmentRuntime environment{};
    Actors *actors{};Logistics *logistics{};Construction *construction{};Combat *combat{};
    Orders *orders{};Recruitment *recruitment{};Fog *fog{};jobs::JobPool jobs{};
    MatchPlayer *players{};uint32_t *owner_index{};ecs::EcsEntity *initial_entities{};
    ecs::EcsEntity *dead_bodies{};uint32_t death_capacity{};
    uint32_t player_count{},initial_count{};uint64_t step_ns{},tick{};bool failed{},restoring{};
    MatchActorFrame *frames{};uint32_t *frame_index{};uint32_t frame_count{},frame_capacity{};
    uint64_t dropped_frames{};float corpse_loot_range{},ground_item_reach{};StainRuntime *stains{};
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
const AppearanceLayout *match_appearance_layout(const MatchConfig &,const char *race);
bool match_appearance_code(const AppearanceLayout *,const MatchAppearanceChoice *,uint32_t count,uint64_t *out);
bool match_player_index(const MatchRuntime &,ecs::EcsEntity owner,uint32_t *out);
bool match_visible(const MatchRuntime &,ecs::EcsEntity owner,float x,float z);
// Read-only local vicinity permission. Shares actual 3D reach + fog with
// ground actions, but does not require idle/readiness or authorize mutation.
bool match_ground_observable(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float y,float z);
bool match_storage_observable(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity storage);
bool match_target_visible(void *context,ecs::EcsEntity owner,ecs::EcsEntity target);
OrderResult match_issue(MatchRuntime *,ecs::EcsEntity owner,const ecs::EcsEntity *,uint32_t count,OrderCommand,bool append);
// Stable-key local entry point; the same authoritative dispatcher and owner
// checks as the temporary native enum adapter. No wire identities implied.
OrderResult match_issue_key(MatchRuntime *,ecs::EcsEntity owner,const ecs::EcsEntity *,uint32_t count,const char *key,OrderCommand,bool append);
// Read-only acceptance from the exact native order descriptor. This does not
// reserve routes or guarantee the later physical subsystem succeeds.
bool match_order_can_issue(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,const OrderCommand &);
// Immediate native semantics use one validated boundary. These local entity
// and catalog fields are never serialized; portable immediate schemas are a
// separate future adapter, like the existing portable actor order.
enum ImmediateKind : uint8_t { IMMEDIATE_RECIPE,IMMEDIATE_RECRUIT,IMMEDIATE_CANCEL_RECRUIT,IMMEDIATE_EQUIP_SLOT,
    IMMEDIATE_UNEQUIP_SLOT,IMMEDIATE_DISPOSE_CORPSE,IMMEDIATE_RETRY_LOGISTICS,IMMEDIATE_FOUND,IMMEDIATE_PLACE_SITE,IMMEDIATE_LOOT_CORPSE,IMMEDIATE_LOOT_INSTANCE,IMMEDIATE_EQUIP_INSTANCE,IMMEDIATE_DROP_INSTANCE,IMMEDIATE_PICKUP_INSTANCE,IMMEDIATE_DROP_STACK,IMMEDIATE_PICKUP_STACK,IMMEDIATE_GRID_STOW,IMMEDIATE_GRID_TAKE,IMMEDIATE_GRID_REPOSITION,IMMEDIATE_GRID_STOW_INSTANCE,IMMEDIATE_GRID_TAKE_INSTANCE,IMMEDIATE_GRID_REPOSITION_INSTANCE,IMMEDIATE_GRID_DROP_STACK,IMMEDIATE_GRID_PICKUP_STACK,IMMEDIATE_GRID_DROP_INSTANCE,IMMEDIATE_GRID_PICKUP_INSTANCE,IMMEDIATE_STORAGE_INSTANCE_TRANSFER,IMMEDIATE_GRID_TRANSFER,IMMEDIATE_GRID_TRANSFER_INSTANCE,IMMEDIATE_CANCEL_RECIPE,IMMEDIATE_LOOT_SLOT_INSTANCE,IMMEDIATE_LOOT_GRIP };
struct ImmediateCommand {ecs::EcsEntity subject{},storage{};uint32_t choice{},slot{};float x{},z{};uint64_t quantity{};uint64_t source_revision{},destination_revision{};InventoryEndpoint endpoint{};uint64_t grid_identity{};StoragePlacement grid_placement{};uint64_t ground_identity{},ground_revision{};ecs::EcsEntity grid_destination{};InventoryGridTransferGesture grid_transfer{};uint64_t grid_merge{};};
struct ImmediateResult {bool accepted{};uint32_t native_status{UINT32_MAX};ecs::EcsEntity created{};bool wrote_created{};};
const char *immediate_key(ImmediateKind);
ImmediateResult match_execute_immediate(MatchRuntime *,ecs::EcsEntity owner,ImmediateKind,const ImmediateCommand &);
ImmediateResult match_execute_immediate_key(MatchRuntime *,ecs::EcsEntity owner,const char *key,const ImmediateCommand &);
// Immediate player actions share match lifetime/owner checks and the same
// busy-state policy in UI, local play and future remote command dispatch.
bool match_can_change_equipment(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity actor);
LogisticsStatus match_recipe_start_status(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recipe);
LogisticsStatus match_recipe_start(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recipe);
LogisticsStatus match_recipe_cancel(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity building);
RecruitmentStatus match_recruitment_start(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recruitment);
RecruitmentStatus match_recruitment_cancel(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity building);
InventoryStatus match_equip_slot(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity storage,uint32_t slot,uint32_t resource);
// Stable item identity resolves through the authoritative world, never a
// client-provided local handle or a resource-only automatic selection.
InventoryStatus match_equip_item_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t item_identity,uint32_t slot);
// Actual owned storage↔equipped slot, exact item/source/destination revisions.
// Preview and commit use the same validated native transfer, not guessed stock.
InventoryStatus match_storage_instance_transfer(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t storage_identity,
        uint64_t item_identity,uint32_t actor_slot,bool to_actor,uint64_t source_revision,uint64_t destination_revision,bool commit=true);
InventoryStatus match_drop_item_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t item_identity,uint32_t slot,uint64_t source_revision,float x,float z);
InventoryStatus match_pickup_item_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t item_identity,uint32_t slot,uint64_t ground_revision,uint64_t destination_revision);
InventoryStatus match_drop_stack(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,InventoryEndpoint,ResourceAmount,uint64_t source_revision,float x,float z,ecs::EcsEntity *out,bool commit=true);
InventoryStatus match_pickup_stack(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t ground_identity,InventoryEndpoint,uint64_t quantity,uint64_t ground_revision,uint64_t destination_revision,bool commit=true);
InventoryStatus match_grid_stow(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint32_t grip_slot,InventoryGridGesture,ResourceAmount,StoragePlacement,uint64_t merge_stack=0);
InventoryStatus match_grid_take(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint32_t grip_slot,InventoryGridGesture,uint64_t stack,uint64_t quantity);
InventoryStatus match_grid_reposition(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint64_t stack,uint64_t bag_revision,StoragePlacement);
InventoryStatus match_grid_transfer(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t source_bag,uint64_t destination_bag,uint32_t empty_grip,InventoryGridTransferGesture,uint64_t stack,uint64_t quantity,StoragePlacement,uint64_t merge_stack=0,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus match_grid_transfer_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t source_bag,uint64_t destination_bag,uint32_t empty_grip,InventoryGridTransferGesture,uint64_t item_identity,StoragePlacement,InventoryGridMode mode=InventoryGridMode::commit);

InventoryStatus match_grid_drop_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint32_t empty_grip,InventoryGridGesture,uint64_t item_identity,float x,float z);
InventoryStatus match_grid_pickup_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t item_identity,uint64_t ground_revision,uint64_t bag_identity,uint32_t empty_grip,InventoryGridGesture,StoragePlacement);
InventoryStatus match_grid_stow_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint32_t source_slot,InventoryGridGesture,uint64_t item_identity,StoragePlacement);
InventoryStatus match_grid_take_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint32_t destination_slot,InventoryGridGesture,uint64_t item_identity);
InventoryStatus match_grid_reposition_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint64_t item_identity,uint64_t bag_revision,StoragePlacement);
InventoryStatus match_grid_drop_stack(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag_identity,uint32_t empty_grip,InventoryGridGesture,uint64_t stack,uint64_t quantity,float x,float z,ecs::EcsEntity *out);
InventoryStatus match_grid_pickup_stack(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t ground_identity,uint64_t ground_revision,uint64_t bag_identity,uint32_t empty_grip,InventoryGridGesture,uint64_t quantity,StoragePlacement,uint64_t merge_stack=0);
InventoryStatus match_unequip_slot(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot);
bool match_corpse_observable(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity corpse);
InventoryStatus match_loot_slot_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t corpse_identity,uint64_t item_identity,
        uint32_t source_slot,uint32_t destination_slot,uint64_t source_revision,uint64_t destination_revision,bool commit=true);
InventoryStatus match_loot_grip(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t corpse_identity,ResourceAmount,
        uint32_t source_slot,uint32_t destination_slot,uint64_t source_revision,uint64_t destination_revision,bool commit=true);
InventoryStatus match_loot_item_instance(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity item);
InventoryStatus match_loot_corpse(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity corpse,
                                  ResourceAmount,uint32_t source_slot=UINT32_MAX);
InventoryStatus match_dispose_empty_corpse(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity body);
LogisticsStatus match_retry_logistics(MatchRuntime *,ecs::EcsEntity owner,ecs::EcsEntity actor);
PlacementStatus match_check_placement(const MatchRuntime &,ecs::EcsEntity owner,uint32_t definition,float x,float z,bool headquarters);
PlacementChoice match_snap_placement(MatchRuntime &,ecs::EcsEntity owner,uint32_t definition,float x,float z,bool headquarters,float radius);
PlacementStatus match_place_headquarters(MatchRuntime *,ecs::EcsEntity owner,float x,float z,ecs::EcsEntity *out);
ConstructionStatus match_place_site(MatchRuntime *,ecs::EcsEntity owner,uint32_t definition,float x,float z,ecs::EcsEntity *out);
// Borrowed until next tick. Null means no active/committed action this tick.
const MatchActorFrame *match_actor_frame(const MatchRuntime &,ecs::EcsEntity);
// Read-only reconstruction of observed action fields, not authority.
bool match_observed_logistics(const MatchRuntime *,const Logistics *,ecs::EcsEntity,LogisticsTask *);
bool match_observed_combat(const MatchRuntime *,const Combat *,ecs::EcsEntity,CombatTask *);
}
