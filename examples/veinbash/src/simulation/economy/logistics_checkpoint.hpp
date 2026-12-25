#pragma once
#include "simulation/world/checkpoint_support.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// Rows retain native task execution order (explicit sequence of stable
// actors/buildings). The sparse pool is restored in that order; equal-stock
// contention never accidentally gains priority from candidate local handles.
// The enclosing checkpoint verifies authored content, restored terrain,
// exact stable identities, inventory and movement before this step.
struct LogisticsCheckpointRow {
    uint64_t actor{},owner{},source{},storage{},elapsed_ns{},requested{},loaded{},delivered{},commit_tick{},commit_amount{};
    uint64_t stalled_ns{},best_rank{UINT64_MAX};
    uint32_t sequence{},kind{},phase{},status{},commit_kind{},route_link{};
    uint32_t best_detour_goal{UINT32_MAX},best_detour_steps{UINT32_MAX},best_waypoint_goal{UINT32_MAX},failed_count{};
    uint32_t failed_slots[access_failed_slot_limit]{};
    double best_distance{},best_detour_distance{},best_waypoint_distance{},best_target_distance{};
    char resource[128]{};
    bool queued_access{},release_pending{},release_storage{},commit_depleted{};
    bool progress_current{},failed_current{},target_observed{};
    // V3/V4 physical tasks bind an actual authored grip on this actor.
    // Staged Gather additionally binds the extraction tool/ground contact;
    // direct Haul has no tool or ground contact. No pooled carrier stock.
    uint64_t tool_id{},ground_id{};
    char primary_slot[128]{},grip_slot[128]{};
    float retired_x{},retired_z{};
    bool ground_stale{};
};
struct RecipeCheckpointRow {
    uint64_t building{},owner{},elapsed_ns{};
    uint32_t sequence{},phase{},status{};
    char recipe[128]{};
};
extern const schema::Schema logistics_checkpoint_schema,physical_logistics_checkpoint_schema,recipe_checkpoint_schema;
// Attach authored inventory capability/layout without provisioning any stock.
// Only unpublished, unsealed candidates; actual inventory checkpoint restores
// all stacks, unique items and reservations separately.
InventoryStatus logistics_checkpoint_attach_inventory(Logistics *,ecs::EcsEntity);
bool logistics_checkpoint_size(const Logistics *,uint32_t *tasks,uint32_t *recipes);
bool logistics_checkpoint_collect(const Logistics *,LogisticsCheckpointRow *,uint32_t task_capacity,uint32_t *task_count,
                                  RecipeCheckpointRow *,uint32_t recipe_capacity,uint32_t *recipe_count,uint64_t *tick);
// Only unpublished candidate with empty native task/recipe pools and restored
// sealed inventory. Malformed whole rows preflight before attach. Discard
// candidate on ANY failure (including unexpected ECS allocation failure).
bool logistics_checkpoint_restore(Logistics *,const LogisticsCheckpointRow *,uint32_t task_count,
                                  const RecipeCheckpointRow *,uint32_t recipe_count,uint64_t tick,size_t scratch_bytes);
bool logistics_checkpoint_claim(const Logistics *,CheckpointComponents);
bool logistics_checkpoint_physical_boundary(const Logistics *);
}
