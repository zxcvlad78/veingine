#pragma once
#include "veingine/schedule/system.hpp"
namespace veingine::schedule {
struct Schedule;
struct ScheduleConfig {
    uint32_t max_systems, max_accesses, max_order_edges;
};
enum ScheduleStatus {
    SCHEDULE_OK,
    SCHEDULE_INVALID,
    SCHEDULE_LIMIT,
    SCHEDULE_CYCLE,
    SCHEDULE_UNCOMPILED,
    SCHEDULE_BUSY,
    SCHEDULE_STOP,
    SCHEDULE_JOB_ERROR,
    SCHEDULE_ACCESS_VIOLATION, // checked build: rejected undeclared access or barrier violation
    SCHEDULE_CALLBACK_EXCEPTION
};
struct ScheduleStats {
    uint32_t systems, batches;
    size_t allocated_bytes;
    uint32_t last_systems, last_parallel_batches, last_serial_batches;
    SystemId failed_system; // UINT32_MAX means no failure
};
// Borrow world and optional job pool for schedule lifetime; owner-thread only.
Schedule *schedule_create(ecs::EcsWorld *, jobs::JobPool *, ScheduleConfig);
void schedule_destroy(Schedule *);
// Copies sorted unique access declarations. Register systems before execution.
ScheduleStatus schedule_add(Schedule *, SystemDesc, SystemId *);
// Explicit dependency in the same phase. Different phases already have loop order.
ScheduleStatus schedule_before(Schedule *, SystemId before, SystemId after);
// Stable topological order, adjacent conflict-free batches. No frame allocations.
ScheduleStatus schedule_compile(Schedule *);
// A native callback exception ends its access scope and reports the failed
// system. Current batch drains, later batches do not run; no rollback/retry.
ScheduleStatus schedule_run(Schedule *, const SystemFrame &);
ScheduleStats schedule_stats(const Schedule *);
ScheduleStatus schedule_last_status(const Schedule *);
// Use with loop_frame/loop_run. A failed system stops the loop.
loop::LoopCallbacks schedule_callbacks(Schedule *);
} // namespace veingine::schedule
