#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::jobs {

enum JobStatus : uint8_t { job_ok, job_invalid, job_busy, job_system_error, job_callback_exception, job_capacity };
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
    uint32_t async_task_capacity{}; // zero disables exclusive asynchronous scopes
};
struct JobState;
// Owns its state; no copying. Initialize with {} and close explicitly.
// The pool accepts one concurrent batch or asynchronous scope; nested callbacks execute serially.
// Open/close and pool lifetime are externally synchronized with entry to API
// calls. A close of a pool with active top-level or nested callbacks reports busy; do not start a
// new dispatch or inspect the pool concurrently with an idle close.
struct JobPool {
    JobState *state{};
};

// A native join failure leaves a stopped state owned by the pool; close may
// be retried, including after a partially failed open. Never free live workers.
// Such a pool accepts no dispatch or new open, and has no usable workers.
bool job_config_valid(const JobConfig &);
JobResult job_pool_open(JobPool *pool, JobConfig config);
JobResult job_pool_close(JobPool *pool);
uint32_t job_worker_count(const JobPool *pool);

} // namespace veingine::jobs
