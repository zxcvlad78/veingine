# Veingine jobs

Independent procedural module `veingine::jobs` uses the native [threading](threading.md)
primitives (POSIX pthreads or Windows CRT/SRW locks). A persistent
worker pool executes explicitly independent index ranges. It neither discovers
data dependencies nor automatically parallelizes arbitrary code. It does not
run rendering/platform callbacks on background threads unless the caller
explicitly submits thread-safe code.

## API and ownership

`pool.hpp` owns lifetime and configuration; `dispatch.hpp` defines range dispatch; `policy.hpp` selects a dispatch mode from measurements. All declarations are in `veingine::jobs`.

```cpp
#include "veingine/jobs/pool.hpp"
#include "veingine/jobs/dispatch.hpp"
#include <stdlib.h>
using namespace veingine::jobs;

static void transform(void* context, size_t begin, size_t end) {
    float* data = static_cast<float*>(context);
    for (size_t i = begin; i < end; ++i) data[i] *= 2.0f;
}

bool process(float* data, size_t count) {
    JobPool pool{};
    // 3 workers + the caller; values are example workload calibration, not defaults.
    const JobConfig config{3, 32, 128, 4096, 32768};
    if (job_pool_open(&pool, config).status != job_ok) {
        // If a native join also failed during rollback, retain ownership or
        // finish shutdown before letting a local owning handle go out of scope.
        if (job_pool_close(&pool).status != job_ok) abort();
        return false;
    }
    JobStats stats{};
    // The operation has no cross-index dependencies. Estimate work per item.
    const auto result=job_parallel_for(&pool, count, 1, job_auto, transform, data, &stats);
    if (job_pool_close(&pool).status != job_ok) abort();
    return result.status==job_ok;
}
```

Open the pool once at engine initialization, not per frame; the snippet shows
explicit lifetime in a self-contained function. `worker_count` is the number of
additional worker threads, so the caller plus 3 workers can use up to 4 cores.
A configuration with zero workers is supported. Construction allocates state,
worker handles and a fixed queue of ranges and starts persistent workers;
submission does not allocate memory or create threads. Ordinary construction
failure releases all partially initialized resources. If a native join also
fails, a stopped pool retains its allocation for an explicit close retry;
worker-visible memory is never freed before all started handles are joined.

`job_parallel_for` returns only when every range has finished. The caller also
takes work from the queue. Ranges partition `[0,count)` without overlap; each
index belongs to one range, and range sizes differ by at most one. A zero-length
batch is a no-op. The callback must be safe to run on any participating thread.
Ordinary range callback exceptions are contained at the native job boundary;
see the failure contract below.
Its context and all referenced storage must remain valid until completion.

The caller is responsible for data dependencies, synchronization of shared
writes, and thread-safety of APIs used inside callbacks. Typical safe work:
per-entity transforms that write to disjoint arrays, independent particles,
visibility checks and other computational kernels. Keep input polling,
graphics submission, order-dependent gameplay, and state updates requiring
main-thread affinity serial unless their API explicitly permits otherwise.

Each pool accepts one concurrent top-level batch; independent submitters see
`job_busy` rather than silently queueing an unbounded batch. Nested calls from
callbacks run synchronously on the current thread, even when targeting a
different pool; they do not consume queue capacity or wait for workers.
Nested callbacks must not acquire dependencies that can deadlock externally.
Explicit close returns busy while a top-level batch or nested callback is running, otherwise
signals workers, joins them, then releases resources. A native join error
leaves a stopped pool with zero usable workers (`job_system_error`); retry
close without dispatching or re-opening. Joined handles are consumed, so
retry joins only the still-active handles. The owning application
must serialize lifetime operations and keep pools alive until all callers
(including nested callbacks) have returned; do not race a successful close
against a new submission or copy an owning pool. The consuming MatchRuntime
and example teardown check pool closure before destroying dependent storage;
if it cannot be closed, they refuse to continue destruction.

## Performance policy

- `job_auto`: parallel only if workers exist, the count can be split into at
  least two ranges meeting the configured minimum grain, item count satisfies
  `min_parallel_items`, and estimated total cost meets `min_parallel_cost`.
  Estimated cost units are caller-defined. Checks avoid integer overflow.
- `job_serial`: run once on caller, suitable for tiny jobs, stateful processing,
  memory-bandwidth-bound kernels, or workload profiling.
- `job_parallel`: bypass estimated threshold/minimum item checks for
  calibration, but respect worker availability, minimum grain, bounded queue,
  and nested serial fallback.

The pool balances ranges and caps range count at `queue_capacity`; it does not
allocate a task for every item. `JobStats.parallel` reports the selected
scheduler path, not a guarantee of CPU overlap. `ranges`, `caller_ranges` and
`worker_ranges` report actual work distribution. For example, on a very short
parallel batch the caller may claim all ranges before another thread wakes.

Calibrate grain and cost thresholds on the actual workload/hardware. Do not
repeat a side-effectful operation merely to select a mode. The diagnostics
compare identical pure compute kernels using the configured serial and
parallel modes; real workloads have different memory and synchronization costs.
The optional pure policy helper `job_choose_mode(JobTiming, minimum_gain_percent)`
returns `job_auto` only when measured median **and** p95 beat serial by the
requested margin and workers actually processed ranges. Invalid or insufficient
measurements keep serial. It does not execute or profile callbacks itself.
The independent `examples/loop_jobs` calibrates two workloads on identical
scratch data before dispatching real ECS systems. There is no hidden timing
heuristic, priority system, dependency graph or guarantee of arbitrary speedup.

## Regression and benchmark

```sh
cmake -S modules/jobs -B /tmp/veingine-jobs -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/veingine-jobs -j1
ctest --test-dir /tmp/veingine-jobs --output-on-failure
/tmp/veingine-jobs/veingine_jobs_test
```

Standalone tests verify exact-once coverage including nonuniform and
`SIZE_MAX` index ranges, bounded queue sizes, auto/forced policy, zero and
multiple worker counts, repeated batches, nested same/cross-pool fallback,
actual simultaneous execution, concurrent busy status, and teardown. The
benchmarks interleave serial and parallel kernels over the same output arrays:
four warmups, 48 measured samples each, p50/p95. No fixed latency/speedup
assertions. Tests use at most three additional workers plus caller.

### Native range callback failures

An ordinary C++ exception propagating out of a range callback is contained
at the job boundary. Every assigned range is attempted at most once and
the batch is joined; `job_callback_exception` and `JobStats.failed_ranges`
report the failed ranges. Serial and nested cross-pool dispatches obey the
same rule. The thread-local nested-dispatch guard and busy counters are
restored, so the pool can be reused or closed. Side effects already made by
a failed callback are not undone, nor is a range retried. Callers must
propagate a failed nested dispatch if their own operation cannot continue.
A failed first native lock before queue admission/idle shutdown returns
`job_system_error` without a partially admitted batch. After admission,
loss of a synchronization invariant (lock/unlock/wait/wake/destroy) cannot
be repaired safely by continuing; the runtime diagnoses it and fails-stop
instead of mutating an unsynchronized queue or freeing worker-visible state.
Linux injection tests distinguish these cases, including a separate child
process for intentional fail-stop.
This is not containment of signals, noexcept termination, or arbitrary
native thread exits or memory corruption.
