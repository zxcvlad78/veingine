#pragma once
#include "veingine/jobs/pool.hpp"

namespace veingine::jobs {
// Exclusive caller-owned scope over an existing persistent pool, not another
// set of threads. Initialize with {}; end after consuming every task. Scope
// operations are owner-thread only and rejected from job callbacks. Pool
// lifetime is externally synchronized as for job_parallel_for.
struct JobAsyncScope {JobPool *pool{};uint64_t id{};};
struct JobTaskHandle {uint64_t scope{},serial{};uint32_t slot{};};
struct JobAsyncLimits {uint32_t workers{},tasks{};size_t ranges{};};
// Physical worker index: owner = 0, persistent helpers = 1..workers.
using JobIndexedRangeFn=void (*)(void *,size_t begin,size_t end,uint32_t worker);
// Immutable configuration; do not inspect concurrently with idle close/open.
bool job_async_limits(const JobPool *,JobAsyncLimits *);
JobResult job_async_begin(JobPool *,JobAsyncScope *);
// All-or-nothing task/range admission. count and minimum_grain must be nonzero;
// range count is bounded by the actual participants and both grain settings.
// No task allocations. Context remains live until finish consumes the handle. Output must be empty.
JobResult job_async_submit(const JobAsyncScope &,size_t count,size_t minimum_grain,
                           JobIndexedRangeFn,void *,JobTaskHandle *);
// Wait for this task, helping any admitted range on the caller. All assigned
// ranges attempted once, callback_exception consumes the ticket as well.
// Jobs may rendezvous with already admitted peers; no arbitrary dependency
// graph or guarantee if a callback waits for work that was never submitted.
JobResult job_async_finish(const JobAsyncScope &,JobTaskHandle *);
// Busy while any ticket remains unconsumed; no silent abandonment or retry.
JobResult job_async_end(JobAsyncScope *);
}
