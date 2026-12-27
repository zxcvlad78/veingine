#pragma once
#include "veingine/jobs/pool.hpp"

namespace veingine::jobs {

enum JobMode : uint8_t { job_auto, job_serial, job_parallel };
using JobRangeFn = void (*)(void *context, size_t begin, size_t end);
struct JobStats {
    bool parallel;
    size_t ranges;
    size_t caller_ranges;
    size_t worker_ranges;
    size_t failed_ranges{}; // native callback exceptions, not rolled-back work
};
// Exact policy prediction without opening a pool. Invalid ranges/counts
// cannot parallelize; nested callers are subject to the same serial policy.
bool job_config_would_parallel(const JobConfig &,size_t count,uint64_t cost,JobMode mode);
// Policy-only prediction; no submission/locking. Pool configuration must remain live.
bool job_would_parallel(const JobPool *pool, size_t count, uint64_t estimated_cost_per_item, JobMode mode);
// Ordinary propagating C++ exceptions are contained. All assigned ranges
// are attempted once and joined; job_callback_exception reports one or more
// failed ranges. Any side effects before a throw remain; no rollback/retry.
JobResult job_parallel_for(JobPool *pool, size_t count, uint64_t estimated_cost_per_item, JobMode mode,
                           JobRangeFn fn, void *context, JobStats *stats = nullptr);

} // namespace veingine::jobs
