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
};
JobResult job_parallel_for(JobPool *pool, size_t count, uint64_t estimated_cost_per_item, JobMode mode,
                           JobRangeFn fn, void *context, JobStats *stats = nullptr);

} // namespace veingine::jobs
