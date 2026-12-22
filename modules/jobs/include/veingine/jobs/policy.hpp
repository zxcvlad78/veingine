#pragma once
#include "veingine/jobs/dispatch.hpp"

namespace veingine::jobs {

// Calibrate equivalent, side-effect-free sample workloads before choosing a
// dispatch mode. Timings are caller-measured; no repeat execution is hidden.
struct JobTiming {
    uint64_t serial_p50_ns, serial_p95_ns, parallel_p50_ns, parallel_p95_ns;
    size_t worker_ranges;
};
JobMode job_choose_mode(JobTiming timing, uint32_t minimum_gain_percent);

} // namespace veingine::jobs
