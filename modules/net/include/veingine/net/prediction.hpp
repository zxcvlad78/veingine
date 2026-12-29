#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine::net {
// A single owner-thread client replay history, not a server authority policy.
// Inputs are fixed-size caller-defined canonical bytes (e.g. schema wire).
// State is caller-owned native POD; history allocates only its input ring.
struct PredictionConfig {
    uint32_t capacity{};
    size_t input_bytes{},state_bytes{},state_alignment{},max_history_bytes{};
};
struct PredictionBuffers {
    void *predicted{},*scratch{};
    size_t predicted_capacity{},scratch_capacity{};
};
enum PredictionStatus:uint8_t {PREDICTION_OK,PREDICTION_INVALID,PREDICTION_LIMIT,PREDICTION_STALE,
                               PREDICTION_REJECTED,PREDICTION_BUSY};
struct PredictionStats {
    size_t allocated_bytes{};
    uint32_t capacity{},pending{};
    uint64_t last_input{},acknowledged{},last_snapshot{};
};
struct PredictionHistory;
// Trusted pure deterministic transition: candidate state only. The input
// span is borrowed during the call; no retaining or changing caller buffers,
// ECS or history. Exceptions/rejections leave predicted state/history intact.
using PredictionStep=bool (*)(void *candidate,const void *input,size_t input_bytes,uint64_t sequence,void *context);
PredictionHistory *prediction_create(PredictionConfig);
bool prediction_destroy(PredictionHistory *); // false only for reentry
PredictionStats prediction_stats(const PredictionHistory *);
// Borrow one exact pending input for a bounded transport retry, clearing
// outputs on failure. Valid only until the next successful mutation/reset
// or destruction. Never returns an acknowledged or unknown command.
bool prediction_input(const PredictionHistory *,uint64_t sequence,const void **,size_t *bytes);
// Explicitly start a new selected/authenticated authority stream, discard
// pending input and set its baseline. Not a network handshake or authorization.
bool prediction_reset(PredictionHistory *,uint64_t acknowledged=0,uint64_t snapshot_sequence=0);
// Record the next contiguous nonzero sequence and simulate locally. A full
// ring rejects; unacknowledged inputs are never overwritten. State/scratch
// and input spans must be disjoint, aligned and sufficiently large.
PredictionStatus prediction_push(PredictionHistory *,uint64_t sequence,const void *input,size_t input_bytes,
                                 const PredictionBuffers &,PredictionStep,void *context=nullptr);
// After an authenticated authoritative snapshot is separately accepted, stage
// its exact native state and replay only still-pending commands in sequence.
// Snapshots strictly increase; ack may stay equal, never go backward or exceed
// recorded input. Publish state and acknowledge history only after all replay
// steps succeed. Authority/predicted/scratch/ring spans must be disjoint.
// No transport messages, RPC or game permission rules are defined here.
PredictionStatus prediction_reconcile(PredictionHistory *,uint64_t snapshot_sequence,uint64_t acknowledged,
                                      const void *authoritative,size_t authoritative_bytes,
                                      const PredictionBuffers &,PredictionStep,void *context=nullptr);
}
