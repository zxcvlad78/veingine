#pragma once
#include "simulation/world/checkpoint_support.hpp"
#include "simulation/combat.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// Stable actor/target/owner and actual strike/recovery/route state. Health and
// corpses remain ECS authority; no pending hit queue or death list is serialized.
// Only capture after combat publication and match corpse retirement.
struct CombatCheckpointRow {
    uint64_t actor{},owner{},target{},elapsed_ns{},retry_ns{},committed_hits{},stalled_ns{},best_rank{UINT64_MAX};
    uint32_t sequence{},phase{},status{},route_link{},reserved_slot{UINT32_MAX};
    uint32_t best_detour_goal{UINT32_MAX},best_detour_steps{UINT32_MAX},best_waypoint_goal{UINT32_MAX},failed_count{};
    uint32_t failed_slots[combat_failed_slot_limit]{};
    double best_distance{},best_detour_distance{},best_waypoint_distance{},best_target_distance{};
    float failed_origin_x{},failed_origin_y{},failed_origin_z{};
    bool progress_current{},failed_current{},target_observed{};
};
extern const schema::Schema combat_checkpoint_schema;
bool combat_checkpoint_collect(const Combat *,CombatCheckpointRow *,uint32_t capacity,uint32_t *count);
// Only unpublished candidate with restored stable identity, health, corpse,
// map and movement. Attach exact native sparse task sequence after complete
// validation. No combat invocation, damage or retirement on loading.
bool combat_checkpoint_restore(Combat *,const CombatCheckpointRow *,uint32_t count,size_t scratch_bytes);
bool combat_checkpoint_claim(const Combat *,CheckpointComponents);
}
