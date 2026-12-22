#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine {

enum JobStatus : uint8_t { job_ok, job_invalid, job_busy, job_system_error };
struct JobResult {
    JobStatus status;
    int error;
};

enum JobMode : uint8_t { job_auto, job_serial, job_parallel };
using JobRangeFn = void (*)(void *context, size_t begin, size_t end);

struct JobConfig {
    uint32_t worker_count; // additional threads; caller also participates
    size_t queue_capacity; // upper bound on ranges per batch
    size_t grain;          // minimum items per parallel range
    size_t min_parallel_items;
    uint64_t min_parallel_cost; // caller-defined estimated work units
};

struct JobStats {
    bool parallel;
    size_t ranges;
    size_t caller_ranges;
    size_t worker_ranges;
};

// Calibrate equivalent, side-effect-free sample workloads before choosing a
// dispatch mode. Timings are caller-measured; no repeat execution is hidden.
struct JobTiming {
    uint64_t serial_p50_ns, serial_p95_ns, parallel_p50_ns, parallel_p95_ns;
    size_t worker_ranges;
};
JobMode job_choose_mode(JobTiming timing, uint32_t minimum_gain_percent);

struct JobState;
// Owns its state; no copying. Initialize with {} and close explicitly.
// The pool accepts one concurrent batch; nested callbacks execute serially.
struct JobPool {
    JobState *state{};
};

JobResult job_pool_open(JobPool *pool, JobConfig config);
JobResult job_pool_close(JobPool *pool);
JobResult job_parallel_for(JobPool *pool, size_t count, uint64_t estimated_cost_per_item, JobMode mode,
                           JobRangeFn fn, void *context, JobStats *stats = nullptr);
uint32_t job_worker_count(const JobPool *pool);

} // namespace veingine
