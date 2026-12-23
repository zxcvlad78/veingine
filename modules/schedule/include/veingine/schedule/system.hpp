#pragma once
#include "veingine/ecs/access.hpp"
#include "veingine/jobs/pool.hpp"
#include "veingine/loop/callbacks.hpp"

namespace veingine::schedule {
enum class Phase : uint8_t { Fixed, Update, Render };
using AccessMode=ecs::EcsAccessMode;
using Access=ecs::EcsAccess;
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
    // true: trusted native callback, declared component reads/writes only,
    // no structural mutation or unsynchronized shared external side effects.
    // Debug/VEINGINE_ECS_CHECK_ACCESS checks ordinary ECS APIs on this thread;
    // raw borrowed pointers and unmanaged threads are not sandboxed.
    bool parallel_safe;      // false: exclusive owner-thread system (may structurally edit)
    uint64_t estimated_cost; // work units for existing job auto policy
};
} // namespace veingine::schedule
