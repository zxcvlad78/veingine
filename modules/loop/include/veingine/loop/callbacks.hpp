#pragma once
#include <stdint.h>

namespace veingine::loop {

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

using LoopFixed = bool (*)(void *, const LoopTick *);
using LoopVariable = bool (*)(void *, const LoopFrame *);
struct LoopCallbacks {
    void *user;
    LoopFixed fixed;
    LoopVariable update;
    LoopVariable render;
};

} // namespace veingine::loop
