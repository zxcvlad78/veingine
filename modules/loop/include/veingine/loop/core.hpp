#pragma once
#include "veingine/loop/callbacks.hpp"

namespace veingine::loop {

enum LoopStatus {
    LOOP_OK,
    LOOP_STOPPED,
    LOOP_INVALID,
    LOOP_CLOCK_ERROR,
    LOOP_CLOCK_REGRESSION,
    LOOP_OVERFLOW
};

struct LoopConfig {
    uint64_t fixed_step_ns;
    uint64_t max_frame_delta_ns;
    uint32_t max_ticks_per_frame;
    uint64_t frame_period_ns; // Zero means no pacing.
};
struct LoopStats {
    uint64_t frames, ticks, simulation_ns, dropped_ns;
    uint64_t clamped_ns, catchup_dropped_ns;
};

struct LoopState {
    LoopConfig config;
    LoopStats stats;
    uint64_t last_ns, accumulator_ns;
    bool initialized, stopped, paused, in_frame;
};

// Zero-initialize state before first init. Caller owns state and callbacks, single owner thread. False from
// any callback requests graceful stop; that callback completes, later ones do not run.
// State fields are read-only to callers except via the functions below.
LoopStatus loop_init(LoopState *state, LoopConfig config, uint64_t initial_ns);
LoopStatus loop_frame(LoopState *state, uint64_t now_ns, LoopCallbacks callbacks, LoopFrame *out = nullptr);
void loop_stop(LoopState *state);
// Pause transitions rebase the input clock; keep fractional simulation debt.
// Paused frames still update/render but run no fixed ticks.
LoopStatus loop_pause(LoopState *state, bool paused, uint64_t now_ns);
// One fixed tick while paused, no variable callbacks or clock change.
LoopStatus loop_step(LoopState *state, LoopCallbacks callbacks);

} // namespace veingine::loop
