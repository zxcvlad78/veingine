#pragma once
#include "simulation/world/checkpoint_support.hpp"
#include "simulation/orders.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// Header row (sequence zero) owns queue metadata and the active command.
// Subsequent sequence numbers describe pending FIFO entries and tickets.
// The enclosing checkpoint must restore movement before the queues. Active
// logistics, construction and combat require matching restored native tasks;
// unsupported running rows fail closed.
struct OrderCheckpointRow {
    uint64_t actor{},owner{},source{},target{},quantity{},ticket{},retry_ns{},storage_wait_ns{},stalled_ns{},best_rank{UINT64_MAX};
    uint32_t sequence{},native_status{},last{},terminal_status{},terminal_native_status{};
    uint32_t best_detour_goal{UINT32_MAX},best_detour_steps{UINT32_MAX},best_waypoint_goal{UINT32_MAX},failed_count{};
    uint32_t failed_slots[access_failed_slot_limit]{};
    double best_distance{},best_detour_distance{},best_waypoint_distance{},best_target_distance{};
    float x{},z{};
    char key[64]{},resource[128]{},terminal_key[64]{};
    bool running{},storage_waiting{},terminal_valid{},route_matches{},progress_current{},failed_current{},target_observed{};
};
extern const schema::Schema order_checkpoint_schema;
bool order_checkpoint_size(const Orders *,uint32_t *count);
bool order_checkpoint_collect(const Orders *,OrderCheckpointRow *,uint32_t capacity,uint32_t *count,uint64_t *ticket);
// Restore only to fresh unpublished candidate after movement. Failed candidate
// is never published even on unexpected native allocation failure.
bool order_checkpoint_restore(Orders *,const OrderCheckpointRow *,uint32_t count,uint64_t ticket,size_t scratch_bytes);
bool order_checkpoint_claim(const Orders *,CheckpointComponents);
}
