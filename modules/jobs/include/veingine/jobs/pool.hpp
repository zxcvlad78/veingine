#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::jobs {

enum JobStatus : uint8_t { job_ok, job_invalid, job_busy, job_system_error, job_callback_exception };
struct JobResult {
    JobStatus status;
    int error;
};
struct JobConfig {
    uint32_t worker_count; // additional threads; caller also participates
    size_t queue_capacity; // upper bound on ranges per batch
    size_t grain;          // minimum items per parallel range
    size_t min_parallel_items;
    uint64_t min_parallel_cost; // caller-defined estimated work units
};
struct JobState;
// Owns its state; no copying. Initialize with {} and close explicitly.
// The pool accepts one concurrent batch; nested callbacks execute serially.
// Open/close and pool lifetime are externally synchronized with entry to API
// calls. A close of a pool with active top-level or nested callbacks reports busy; do not start a
// new dispatch or inspect the pool concurrently with an idle close.
struct JobPool {
    JobState *state{};
};

bool job_config_valid(const JobConfig &);
JobResult job_pool_open(JobPool *pool, JobConfig config);
JobResult job_pool_close(JobPool *pool);
uint32_t job_worker_count(const JobPool *pool);

} // namespace veingine::jobs
