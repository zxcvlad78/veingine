#pragma once
#include <stdint.h>

namespace veingine {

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
struct LoopTick {
    uint64_t tick_index, step_ns, simulation_ns; // Post-step index/time.
};
struct LoopFrame {
    uint64_t frame_index, tick_index, simulation_ns;
    uint64_t raw_delta_ns, delta_ns;
    uint32_t fixed_ticks;
    uint64_t dropped_ns, clamped_ns, catchup_dropped_ns;
    double alpha;
    bool paused;
};
struct LoopState {
    LoopConfig config;
    LoopStats stats;
    uint64_t last_ns, accumulator_ns;
    bool initialized, stopped, paused, in_frame;
};
using LoopFixed = bool (*)(void *, const LoopTick *);
using LoopVariable = bool (*)(void *, const LoopFrame *);
struct LoopCallbacks {
    void *user;
    LoopFixed fixed;
    LoopVariable update;
    LoopVariable render;
};
using LoopNow = bool (*)(void *, uint64_t *);
using LoopSleepUntil = bool (*)(void *, uint64_t);
struct LoopDriver {
    void *user;
    LoopNow now;
    LoopSleepUntil sleep_until;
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
// max_frames == 0 runs until stop/error. With pacing, sleep_until is required.
// Pacing deadlines are absolute timestamps in the same clock domain as now.
LoopStatus loop_run(LoopState *state, LoopDriver driver, LoopCallbacks callbacks, uint64_t max_frames = 0);

// Provided by the POSIX backend. Inject arbitrary monotonic drivers on other platforms.
bool loop_monotonic_now(void *user, uint64_t *out);
bool loop_sleep_until(void *user, uint64_t absolute_ns);

} // namespace veingine
