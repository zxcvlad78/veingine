#pragma once
#include "simulation/world/checkpoint_support.hpp"
#include "simulation/economy/construction.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// Only actual sparse unfinished construction tasks. Completed status remains
// native ConstructionState on the building and immutable authored duration.
// Remaining lifetime site budget is separate, never inferred from live count.
struct ConstructionCheckpointRow {
    uint64_t site{},owner{},worker{},elapsed_ns{},stalled_ns{},best_rank{UINT64_MAX};
    uint32_t sequence{},phase{},status{},route_link{};
    uint32_t best_detour_goal{UINT32_MAX},best_detour_steps{UINT32_MAX},best_waypoint_goal{UINT32_MAX},failed_count{};
    uint32_t failed_slots[access_failed_slot_limit]{};
    double best_distance{},best_detour_distance{},best_waypoint_distance{},best_target_distance{};
    bool progress_current{},failed_current{},target_observed{};
};
extern const schema::Schema construction_checkpoint_schema;
bool construction_checkpoint_collect(const Construction *,ConstructionCheckpointRow *,uint32_t capacity,uint32_t *count,uint32_t *remaining);
// Unpublished candidate only, after stable world/occupancy, inventory,
// movement and logistics. Complete unfinished site coverage, unique worker
// assignments and physical access checked before native attach.
bool construction_checkpoint_restore(Construction *,const ConstructionCheckpointRow *,uint32_t count,uint32_t remaining,size_t scratch_bytes);
bool construction_checkpoint_claim(const Construction *,CheckpointComponents);
}
