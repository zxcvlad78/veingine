#include "veingine/jobs/pool.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/jobs/policy.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/sync.hpp"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

namespace veingine::jobs {


struct JobRange {
    size_t begin, end;
};

struct JobState {
    JobConfig config;
    threading::Mutex mutex;
    threading::Condition available;
    threading::Condition completed;
    threading::Thread *workers;
    JobRange *queue;
    JobRangeFn fn;
    void *context;
    size_t next, count, remaining;
    size_t caller_ranges, worker_ranges, failed_ranges;
    size_t nested_running; // Synchronous nested calls still hold the target pool alive.
    bool running, stopping;
};

static thread_local bool inside_callback = false;

static JobResult result(JobStatus status, int error = 0) { return {status, error}; }

// Resource creation and join errors have explicit recovery. A broken native
// synchronization invariant after admission cannot safely continue mutating a
// shared queue or release storage that may still have waiters.
static void sync_or_abort(int error){
    if(error){fprintf(stderr,"veingine jobs: native synchronization invariant failed (%d)\n",error);abort();}
}

static bool execute(JobRangeFn fn, void *context, JobRange range) {
    const bool previous = inside_callback;
    inside_callback = true;
    bool ok = true;
    try {
        fn(context, range.begin, range.end);
    } catch (...) {
        ok = false;
    }
    inside_callback = previous;
    return ok;
}

static void *worker_main(void *opaque) {
    auto *state = static_cast<JobState *>(opaque);
    sync_or_abort(threading::mutex_lock(&state->mutex));
    for (;;) {
        while (!state->stopping && state->next == state->count)
            sync_or_abort(threading::condition_wait(&state->available, &state->mutex));
        if (state->stopping)
            break;
        const JobRange range = state->queue[state->next++];
        JobRangeFn fn = state->fn;
        void *context = state->context;
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        const bool ok = execute(fn, context, range);
        sync_or_abort(threading::mutex_lock(&state->mutex));
        ++state->worker_ranges;
        if (!ok) ++state->failed_ranges;
        if (--state->remaining == 0)
            sync_or_abort(threading::condition_signal(&state->completed));
    }
    sync_or_abort(threading::mutex_unlock(&state->mutex));
    return nullptr;
}

static void free_state(JobState *state) {
    free(state->workers);
    free(state->queue);
    free(state);
}

bool job_config_valid(const JobConfig &config){
    return config.queue_capacity&&config.grain&&config.queue_capacity<=SIZE_MAX/sizeof(JobRange)&&
           (!config.worker_count||sizeof(threading::Thread)<=SIZE_MAX/config.worker_count);
}

JobResult job_pool_open(JobPool *pool, JobConfig config) {
    if (!pool || pool->state || !job_config_valid(config))
        return result(job_invalid);
    auto *state = static_cast<JobState *>(calloc(1, sizeof(JobState)));
    if (!state)
        return result(job_system_error, ENOMEM);
    state->config = config;
    state->queue = static_cast<JobRange *>(malloc(config.queue_capacity * sizeof(JobRange)));
    if (config.worker_count)
        state->workers = static_cast<threading::Thread *>(calloc(config.worker_count,sizeof(threading::Thread)));
    if (!state->queue || (config.worker_count && !state->workers)) {
        free_state(state);
        return result(job_system_error, ENOMEM);
    }

    int error = threading::mutex_init(&state->mutex);
    if (error) {
        free_state(state);
        return result(job_system_error, error);
    }
    error = threading::condition_init(&state->available);
    if (error) {
        sync_or_abort(threading::mutex_destroy(&state->mutex));
        free_state(state);
        return result(job_system_error, error);
    }
    error = threading::condition_init(&state->completed);
    if (error) {
        sync_or_abort(threading::condition_destroy(&state->available));
        sync_or_abort(threading::mutex_destroy(&state->mutex));
        free_state(state);
        return result(job_system_error, error);
    }

    uint32_t started = 0;
    for (; started < config.worker_count; ++started) {
        error = threading::thread_start(&state->workers[started],worker_main,state);
        if (error)
            break;
    }
    if (started != config.worker_count) {
        sync_or_abort(threading::mutex_lock(&state->mutex));
        state->stopping = true;
        sync_or_abort(threading::condition_broadcast(&state->available));
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        // Preserve the stopped state if a native join unexpectedly fails:
        // never free worker-visible memory until every started handle joins.
        for (uint32_t i=0;i<started;++i)if(state->workers[i].active){
            const int join_error=threading::thread_join(&state->workers[i]);
            if(join_error){state->config.worker_count=started;pool->state=state;return result(job_system_error,join_error);}
        }
        sync_or_abort(threading::condition_destroy(&state->completed));
        sync_or_abort(threading::condition_destroy(&state->available));
        sync_or_abort(threading::mutex_destroy(&state->mutex));
        free_state(state);
        return result(job_system_error, error);
    }
    pool->state = state;
    return result(job_ok);
}

JobResult job_pool_close(JobPool *pool) {
    if (!pool)
        return result(job_invalid);
    JobState *state = pool->state;
    if (!state)
        return result(job_ok);
    if(const int error=threading::mutex_lock(&state->mutex))return result(job_system_error,error);
    if (state->running || state->nested_running) {
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        return result(job_busy);
    }
    state->stopping = true;
    sync_or_abort(threading::condition_broadcast(&state->available));
    sync_or_abort(threading::mutex_unlock(&state->mutex));
    for (uint32_t i=0;i<state->config.worker_count;++i)if(state->workers[i].active){
        const int error=threading::thread_join(&state->workers[i]);
        if(error)return result(job_system_error,error); // stopped, retry close
    }
    sync_or_abort(threading::condition_destroy(&state->completed));
    sync_or_abort(threading::condition_destroy(&state->available));
    sync_or_abort(threading::mutex_destroy(&state->mutex));
    free_state(state);
    pool->state = nullptr;
    return result(job_ok);
}

uint32_t job_worker_count(const JobPool *pool) {
    return pool&&pool->state&&!pool->state->stopping?pool->state->config.worker_count:0;
}

static bool measured_faster(uint64_t serial, uint64_t parallel, uint32_t gain) {
    // ceil(serial * gain / 100) without overflowing uint64_t.
    const uint64_t saving = serial / 100 * gain + (serial % 100 * gain + 99) / 100;
    return parallel < serial && parallel <= serial - saving;
}
JobMode job_choose_mode(JobTiming t, uint32_t minimum_gain_percent) {
    if (minimum_gain_percent >= 100 || !t.worker_ranges || !t.serial_p50_ns || !t.serial_p95_ns ||
        !t.parallel_p50_ns || !t.parallel_p95_ns || t.serial_p95_ns < t.serial_p50_ns ||
        t.parallel_p95_ns < t.parallel_p50_ns)
        return job_serial;
    return measured_faster(t.serial_p50_ns, t.parallel_p50_ns, minimum_gain_percent) &&
                   measured_faster(t.serial_p95_ns, t.parallel_p95_ns, minimum_gain_percent)
               ? job_auto
               : job_serial;
}

static size_t parallel_ranges(const JobConfig &config, size_t count, uint64_t cost, JobMode mode) {
    if (mode == job_serial || inside_callback || !config.worker_count)
        return 1;
    if (mode == job_auto) {
        if (count < config.min_parallel_items)
            return 1;
        // Saturation-free comparison: cost * count >= min_parallel_cost.
        const uint64_t threshold = config.min_parallel_cost / count + (config.min_parallel_cost % count != 0);
        if (cost < threshold)
            return 1;
    }
    size_t ranges = count / config.grain;
    if (ranges > config.queue_capacity)
        ranges = config.queue_capacity;
    return ranges > 1 ? ranges : 1;
}

bool job_config_would_parallel(const JobConfig &config,size_t count,uint64_t cost,JobMode mode){
    return count&&job_config_valid(config)&&mode<=job_parallel&&parallel_ranges(config,count,cost,mode)>1;
}
bool job_would_parallel(const JobPool *pool, size_t count, uint64_t cost, JobMode mode) {
    return pool&&pool->state&&!pool->state->stopping&&count&&mode<=job_parallel&&parallel_ranges(pool->state->config,count,cost,mode)>1;
}
JobResult job_parallel_for(JobPool *pool, size_t count, uint64_t cost, JobMode mode, JobRangeFn fn,
                           void *context, JobStats *stats) {
    if (stats)
        *stats = {};
    if (!pool || !pool->state || !fn || mode > job_parallel)
        return result(job_invalid);
    if (!count)
        return result(job_ok);
    JobState *state = pool->state;
    const size_t ranges = parallel_ranges(state->config, count, cost, mode);
    // Nested ranges on any pool execute synchronously, avoiding wait cycles between pools.
    if (inside_callback) {
        // No queue use or waiting on another batch; just protect the target
        // lifetime so close cannot free an otherwise idle cross-pool target
        // while a nested callback is running.
        if(const int error=threading::mutex_lock(&state->mutex))return result(job_system_error,error);
        if(state->stopping||state->nested_running==SIZE_MAX){
            sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_busy);
        }
        ++state->nested_running;
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        const bool ok = execute(fn, context, {0, count});
        sync_or_abort(threading::mutex_lock(&state->mutex));
        --state->nested_running;
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        if (stats)
            *stats = {false, 1, 1, 0, size_t(!ok)};
        return result(ok ? job_ok : job_callback_exception);
    }

    if(const int error=threading::mutex_lock(&state->mutex))return result(job_system_error,error);
    if (state->running || state->stopping) {
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        return result(job_busy);
    }
    state->running = true;
    if (ranges == 1) {
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        const bool ok = execute(fn, context, {0, count});
        sync_or_abort(threading::mutex_lock(&state->mutex));
        state->running = false;
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        if (stats)
            *stats = {false, 1, 1, 0, size_t(!ok)};
        return result(ok ? job_ok : job_callback_exception);
    }

    // Balanced, disjoint ranges using quotient/remainder, without multiplication overflow.
    const size_t base = count / ranges, extra = count % ranges;
    size_t offset = 0;
    for (size_t i = 0; i < ranges; ++i) {
        const size_t end = offset + base + (i < extra);
        state->queue[i] = {offset, end};
        offset = end;
    }
    state->fn = fn;
    state->context = context;
    state->next = 0;
    state->count = ranges;
    state->remaining = ranges;
    state->caller_ranges = state->worker_ranges = state->failed_ranges = 0;
    sync_or_abort(threading::condition_broadcast(&state->available));

    while (state->next < state->count) {
        const JobRange range = state->queue[state->next++];
        sync_or_abort(threading::mutex_unlock(&state->mutex));
        const bool ok = execute(fn, context, range);
        sync_or_abort(threading::mutex_lock(&state->mutex));
        ++state->caller_ranges;
        if (!ok) ++state->failed_ranges;
        --state->remaining;
    }
    while (state->remaining)
        sync_or_abort(threading::condition_wait(&state->completed, &state->mutex));
    const bool ok = state->failed_ranges == 0;
    if (stats)
        *stats = {true, ranges, state->caller_ranges, state->worker_ranges, state->failed_ranges};
    state->fn = nullptr;
    state->context = nullptr;
    state->running = false;
    sync_or_abort(threading::mutex_unlock(&state->mutex));
    return result(ok ? job_ok : job_callback_exception);
}

} // namespace veingine::jobs
