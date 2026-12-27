#include "veingine/jobs/pool.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/jobs/policy.hpp"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>

namespace veingine::jobs {


struct JobRange {
    size_t begin, end;
};

struct JobState {
    JobConfig config;
    pthread_mutex_t mutex;
    pthread_cond_t available;
    pthread_cond_t completed;
    pthread_t *workers;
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
    pthread_mutex_lock(&state->mutex);
    for (;;) {
        while (!state->stopping && state->next == state->count)
            pthread_cond_wait(&state->available, &state->mutex);
        if (state->stopping)
            break;
        const JobRange range = state->queue[state->next++];
        JobRangeFn fn = state->fn;
        void *context = state->context;
        pthread_mutex_unlock(&state->mutex);
        const bool ok = execute(fn, context, range);
        pthread_mutex_lock(&state->mutex);
        ++state->worker_ranges;
        if (!ok) ++state->failed_ranges;
        if (--state->remaining == 0)
            pthread_cond_signal(&state->completed);
    }
    pthread_mutex_unlock(&state->mutex);
    return nullptr;
}

static void free_state(JobState *state) {
    free(state->workers);
    free(state->queue);
    free(state);
}

bool job_config_valid(const JobConfig &config){
    return config.queue_capacity&&config.grain&&config.queue_capacity<=SIZE_MAX/sizeof(JobRange)&&
           (!config.worker_count||sizeof(pthread_t)<=SIZE_MAX/config.worker_count);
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
        state->workers = static_cast<pthread_t *>(malloc(config.worker_count * sizeof(pthread_t)));
    if (!state->queue || (config.worker_count && !state->workers)) {
        free_state(state);
        return result(job_system_error, ENOMEM);
    }

    int error = pthread_mutex_init(&state->mutex, nullptr);
    if (error) {
        free_state(state);
        return result(job_system_error, error);
    }
    error = pthread_cond_init(&state->available, nullptr);
    if (error) {
        pthread_mutex_destroy(&state->mutex);
        free_state(state);
        return result(job_system_error, error);
    }
    error = pthread_cond_init(&state->completed, nullptr);
    if (error) {
        pthread_cond_destroy(&state->available);
        pthread_mutex_destroy(&state->mutex);
        free_state(state);
        return result(job_system_error, error);
    }

    uint32_t started = 0;
    for (; started < config.worker_count; ++started) {
        error = pthread_create(&state->workers[started], nullptr, worker_main, state);
        if (error)
            break;
    }
    if (started != config.worker_count) {
        pthread_mutex_lock(&state->mutex);
        state->stopping = true;
        pthread_cond_broadcast(&state->available);
        pthread_mutex_unlock(&state->mutex);
        for (uint32_t i = 0; i < started; ++i)
            pthread_join(state->workers[i], nullptr);
        pthread_cond_destroy(&state->completed);
        pthread_cond_destroy(&state->available);
        pthread_mutex_destroy(&state->mutex);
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
    pthread_mutex_lock(&state->mutex);
    if (state->running || state->nested_running) {
        pthread_mutex_unlock(&state->mutex);
        return result(job_busy);
    }
    state->stopping = true;
    pthread_cond_broadcast(&state->available);
    pthread_mutex_unlock(&state->mutex);
    for (uint32_t i = 0; i < state->config.worker_count; ++i)
        pthread_join(state->workers[i], nullptr);
    pthread_cond_destroy(&state->completed);
    pthread_cond_destroy(&state->available);
    pthread_mutex_destroy(&state->mutex);
    free_state(state);
    pool->state = nullptr;
    return result(job_ok);
}

uint32_t job_worker_count(const JobPool *pool) {
    return pool && pool->state ? pool->state->config.worker_count : 0;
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
    return pool&&pool->state&&count&&mode<=job_parallel&&parallel_ranges(pool->state->config,count,cost,mode)>1;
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
        pthread_mutex_lock(&state->mutex);
        if(state->stopping||state->nested_running==SIZE_MAX){
            pthread_mutex_unlock(&state->mutex);return result(job_busy);
        }
        ++state->nested_running;
        pthread_mutex_unlock(&state->mutex);
        const bool ok = execute(fn, context, {0, count});
        pthread_mutex_lock(&state->mutex);
        --state->nested_running;
        pthread_mutex_unlock(&state->mutex);
        if (stats)
            *stats = {false, 1, 1, 0, size_t(!ok)};
        return result(ok ? job_ok : job_callback_exception);
    }

    pthread_mutex_lock(&state->mutex);
    if (state->running || state->stopping) {
        pthread_mutex_unlock(&state->mutex);
        return result(job_busy);
    }
    state->running = true;
    if (ranges == 1) {
        pthread_mutex_unlock(&state->mutex);
        const bool ok = execute(fn, context, {0, count});
        pthread_mutex_lock(&state->mutex);
        state->running = false;
        pthread_mutex_unlock(&state->mutex);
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
    pthread_cond_broadcast(&state->available);

    while (state->next < state->count) {
        const JobRange range = state->queue[state->next++];
        pthread_mutex_unlock(&state->mutex);
        const bool ok = execute(fn, context, range);
        pthread_mutex_lock(&state->mutex);
        ++state->caller_ranges;
        if (!ok) ++state->failed_ranges;
        --state->remaining;
    }
    while (state->remaining)
        pthread_cond_wait(&state->completed, &state->mutex);
    const bool ok = state->failed_ranges == 0;
    if (stats)
        *stats = {true, ranges, state->caller_ranges, state->worker_ranges, state->failed_ranges};
    state->fn = nullptr;
    state->context = nullptr;
    state->running = false;
    pthread_mutex_unlock(&state->mutex);
    return result(ok ? job_ok : job_callback_exception);
}

} // namespace veingine::jobs
