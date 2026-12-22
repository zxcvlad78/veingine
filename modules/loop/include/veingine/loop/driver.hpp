#pragma once
#include "veingine/loop/core.hpp"

namespace veingine::loop {

using LoopNow = bool (*)(void *, uint64_t *);
using LoopSleepUntil = bool (*)(void *, uint64_t);
struct LoopDriver {
    void *user;
    LoopNow now;
    LoopSleepUntil sleep_until;
};

// max_frames == 0 runs until stop/error. With pacing, sleep_until is required.
// Pacing deadlines are absolute timestamps in the same clock domain as now.
LoopStatus loop_run(LoopState *state, LoopDriver driver, LoopCallbacks callbacks, uint64_t max_frames = 0);

} // namespace veingine::loop
