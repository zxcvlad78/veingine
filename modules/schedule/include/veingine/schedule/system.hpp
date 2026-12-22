#pragma once
#include "veingine/ecs/types.hpp"
#include "veingine/jobs/pool.hpp"
#include "veingine/loop/callbacks.hpp"

namespace veingine::schedule {
enum class Phase : uint8_t { Fixed, Update, Render };
enum class AccessMode : uint8_t { Read, Write };
struct Access {
    ecs::EcsComponent component;
    AccessMode mode;
};
struct SystemFrame {
    Phase phase;
    const loop::LoopTick *tick;   // valid only for Fixed
    const loop::LoopFrame *frame; // valid only for Update/Render
    jobs::JobPool *jobs;          // nested work uses existing pool
};
using SystemFn = bool (*)(ecs::EcsWorld *, const SystemFrame &, void *);
using SystemId = uint32_t;
struct SystemDesc {
    Phase phase;
    SystemFn run;
    void *user;
    const Access *access;
    uint32_t access_count;
    bool parallel_safe;      // false: exclusive owner-thread system (may structurally edit)
    uint64_t estimated_cost; // work units for existing job auto policy
};
} // namespace veingine::schedule
