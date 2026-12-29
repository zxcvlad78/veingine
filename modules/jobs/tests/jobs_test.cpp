#include "veingine/jobs/dispatch.hpp"
#include "veingine/jobs/policy.hpp"
#include "veingine/jobs/pool.hpp"
#include <errno.h>
#include "veingine/threading/thread.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <stdlib.h>
#if defined(VEINGINE_TEST_WRAP_PTHREAD_CREATE)
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace veingine::jobs;
namespace t=veingine::threading;
namespace l=veingine::loop;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                          \
            abort();                                                                                         \
        }                                                                                                    \
    } while (false)

// Test instrumentation uses native atomic operations on corresponding storage
// types, avoiding data races even if an erroneous partition overlaps ranges.
// This is not a second production atomic API; benchmark kernels use no atomics.
#if defined(_WIN32)
using Probe=LONG;
static uint32_t probe_add(Probe *p){return uint32_t(InterlockedExchangeAdd(p,1));}
static uint32_t probe_load(Probe *p){return uint32_t(InterlockedCompareExchange(p,0,0));}
static void probe_store(Probe *p){InterlockedExchange(p,1);}
#else
using Probe=uint32_t;
static uint32_t probe_add(Probe *p){return __atomic_fetch_add(p,1u,__ATOMIC_ACQ_REL);}
static uint32_t probe_load(Probe *p){return __atomic_load_n(p,__ATOMIC_ACQUIRE);}
static void probe_store(Probe *p){__atomic_store_n(p,1u,__ATOMIC_RELEASE);}
#endif
static uint64_t ns(){uint64_t time{};CHECK(l::loop_monotonic_now(nullptr,&time));return time;}
static void sleep_us(uint64_t us){const auto now=ns();CHECK(us<=(UINT64_MAX-now)/1000&&l::loop_sleep_until(nullptr,now+us*1000));}

#if defined(VEINGINE_TEST_WRAP_PTHREAD_CREATE)
static unsigned fail_create_countdown,fail_join_countdown,fail_lock_countdown,fail_unlock_countdown;
extern "C" int __real_pthread_mutex_unlock(pthread_mutex_t *);
extern "C" int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex){
    if(fail_unlock_countdown&&--fail_unlock_countdown==0)return EINVAL;
    return __real_pthread_mutex_unlock(mutex);
}
extern "C" int __real_pthread_mutex_lock(pthread_mutex_t *);
extern "C" int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex){
    if(fail_lock_countdown&&--fail_lock_countdown==0)return EAGAIN;
    return __real_pthread_mutex_lock(mutex);
}
extern "C" int __real_pthread_join(pthread_t,void **);
extern "C" int __wrap_pthread_join(pthread_t thread,void **result){
    if(fail_join_countdown&&--fail_join_countdown==0)return EAGAIN;
    return __real_pthread_join(thread,result);
}
extern "C" int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
extern "C" int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *),
                                     void *context) {
    if (fail_create_countdown && --fail_create_countdown == 0)
        return EAGAIN;
    return __real_pthread_create(thread, attr, fn, context);
}
static void unexpected_dispatch(void *,size_t,size_t){CHECK(false);}
static void count_single(void *opaque,size_t begin,size_t end){*static_cast<size_t *>(opaque)+=end-begin;}
static void initial_native_lock_failure(){
    // With no workers these injected failures happen before queue admission
    // or shutdown, not during an irreversible synchronization transition.
    JobPool pool{};CHECK(job_pool_open(&pool,{0,8,1,0,0}).status==job_ok);
    JobStats stats{};fail_lock_countdown=1;
    auto failed=job_parallel_for(&pool,1,1,job_serial,unexpected_dispatch,nullptr,&stats);
    CHECK(failed.status==job_system_error&&failed.error==EAGAIN&&!stats.ranges&&pool.state&&!fail_lock_countdown);
    fail_lock_countdown=1;failed=job_pool_close(&pool);
    CHECK(failed.status==job_system_error&&failed.error==EAGAIN&&pool.state&&!fail_lock_countdown);
    size_t worked=0;
    CHECK(job_parallel_for(&pool,3,1,job_parallel,count_single,&worked,&stats).status==job_ok&&worked==3);
    CHECK(job_pool_close(&pool).status==job_ok&&!pool.state);
}
static void admitted_native_sync_failure(){
    const pid_t child=fork();CHECK(child>=0);
    if(!child){
        const rlimit no_core{0,0};if(setrlimit(RLIMIT_CORE,&no_core))_exit(3);
        JobPool pool{};if(job_pool_open(&pool,{0,8,1,0,0}).status!=job_ok)_exit(3);
        fail_unlock_countdown=1;
        // Unlike a pre-admission lock error, failure to unlock after setting
        // running leaves an uncertain queue invariant: fail-stop, not continue.
        size_t worked=0;job_parallel_for(&pool,1,1,job_serial,count_single,&worked);_exit(2);
    }
    int status{};CHECK(waitpid(child,&status,0)==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGABRT);
}
static void partial_startup_failure() {
    JobPool pool{};
    fail_create_countdown = 2;
    auto failed = job_pool_open(&pool, {3, 8, 1, 0, 0});
    CHECK(fail_create_countdown == 0 && failed.status == job_system_error && failed.error == EAGAIN &&
          !pool.state);
    CHECK(job_pool_open(&pool, {1, 8, 1, 0, 0}).status == job_ok);
    CHECK(job_pool_close(&pool).status == job_ok);
    // If native startup rollback cannot join a worker, retain the stopped
    // allocation and let close retry rather than releasing live memory.
    fail_create_countdown=2;fail_join_countdown=1;
    failed=job_pool_open(&pool,{3,8,1,0,0});
    CHECK(failed.status==job_system_error&&failed.error==EAGAIN&&pool.state&&!fail_create_countdown&&!fail_join_countdown);
    CHECK(!job_worker_count(&pool)&&!job_would_parallel(&pool,8,1,job_parallel)&&
          job_parallel_for(&pool,1,1,job_serial,unexpected_dispatch,nullptr).status==job_busy&&
          job_pool_open(&pool,{1,8,1,0,0}).status==job_invalid);
    CHECK(job_pool_close(&pool).status==job_ok&&!pool.state);
    // Successful joins are consumed; a later join failure retries only the
    // live handle, never rejoining an already joined native thread.
    CHECK(job_pool_open(&pool,{2,8,1,0,0}).status==job_ok);
    fail_join_countdown=2;failed=job_pool_close(&pool);
    CHECK(failed.status==job_system_error&&failed.error==EAGAIN&&pool.state&&!fail_join_countdown);
    CHECK(!job_worker_count(&pool)&&!job_would_parallel(&pool,8,1,job_parallel)&&
          job_parallel_for(&pool,1,1,job_parallel,unexpected_dispatch,nullptr).status==job_busy);
    CHECK(job_pool_close(&pool).status==job_ok&&!pool.state);
}
#endif

struct Counts {
    Probe *cells;
    size_t length;
};
static void count_range(void *opaque, size_t begin, size_t end) {
    auto *counts = static_cast<Counts *>(opaque);
    CHECK(begin < end && end <= counts->length);
    for (size_t i = begin; i < end; ++i)
        probe_add(&counts->cells[i]);
}

static void ranges_test() {
    JobPool pool{};
    CHECK(job_pool_open(&pool, {3, 5, 7, 32, 500}).status == job_ok);
    CHECK(job_worker_count(&pool) == 3);
    Probe cells[103]{};
    Counts counts{cells, 103};
    JobStats stats{};
    CHECK(job_parallel_for(&pool, 0, 100, job_parallel, count_range, &counts, &stats).status == job_ok);
    CHECK(!stats.ranges);
    CHECK(job_parallel_for(&pool, 8, 100, job_auto, count_range, &counts, &stats).status == job_ok);
    CHECK(!stats.parallel && stats.caller_ranges == 1 && stats.ranges == 1);
    CHECK(job_parallel_for(&pool, 103, 1, job_auto, count_range, &counts, &stats).status == job_ok);
    CHECK(!stats.parallel && stats.worker_ranges == 0);
    CHECK(job_parallel_for(&pool, 103, 100, job_auto, count_range, &counts, &stats).status == job_ok);
    CHECK(stats.parallel && stats.ranges == 5 && stats.caller_ranges + stats.worker_ranges == 5);
    CHECK(job_parallel_for(&pool, 103, UINT64_MAX, job_serial, count_range, &counts, &stats).status ==
          job_ok);
    CHECK(!stats.parallel && stats.caller_ranges == 1);
    CHECK(job_parallel_for(&pool, 13, UINT64_MAX, job_parallel, count_range, &counts, &stats).status ==
          job_ok);
    CHECK(!stats.parallel); // fewer than two minimum-size ranges
    for (size_t i = 0; i < 103; ++i)
        CHECK(uint32_t(cells[i]) == 3u + (i < 8) + (i < 13));
    for (unsigned repeat = 0; repeat < 100; ++repeat) {
        CHECK(job_parallel_for(&pool, 103, UINT64_MAX, job_parallel, count_range, &counts, &stats).status ==
              job_ok);
        CHECK(stats.parallel && stats.ranges == 5 && stats.caller_ranges + stats.worker_ranges == 5);
    }
    for (size_t i = 0; i < 103; ++i)
        CHECK(uint32_t(cells[i]) == 103u + (i < 8) + (i < 13));
    CHECK(job_pool_open(&pool, {1, 1, 1, 0, 0}).status == job_invalid);
    CHECK(job_pool_close(&pool).status == job_ok && !pool.state);
    CHECK(job_pool_close(&pool).status == job_ok);
    CHECK(job_pool_open(&pool, {0, 8, 1, 0, 0}).status == job_ok);
    CHECK(job_worker_count(&pool) == 0);
    CHECK(job_parallel_for(&pool, 103, 1, job_parallel, count_range, &counts, &stats).status == job_ok);
    CHECK(!stats.parallel && stats.caller_ranges == 1 && !stats.worker_ranges);
    CHECK(job_pool_close(&pool).status == job_ok);
    CHECK(job_pool_open(&pool, {0, 0, 1, 0, 0}).status == job_invalid);
    CHECK(job_pool_open(&pool, {0, 1, 0, 0, 0}).status == job_invalid);
    CHECK(job_pool_open(&pool, {0, SIZE_MAX, 1, 0, 0}).status == job_invalid);
}

struct Nested {
    JobPool *pool;
    Probe cells[41];
    Probe nested_calls;
};
static void nested_outer(void *opaque, size_t begin, size_t end) {
    auto *data = static_cast<Nested *>(opaque);
    Counts counts{data->cells + begin, end - begin};
    JobStats stats{};
    CHECK(job_parallel_for(data->pool, end - begin, 100, job_parallel, count_range, &counts, &stats).status ==
          job_ok);
    CHECK(!stats.parallel && stats.ranges == 1 && stats.caller_ranges == 1);
    probe_add(&data->nested_calls);
}

struct NestedClose {JobPool *target;JobResult close_result,dispatch_result;};
static void nested_close_target(void *opaque,size_t,size_t){
    auto &data=*static_cast<NestedClose *>(opaque);
    data.close_result=job_pool_close(data.target);
}
static void nested_close_outer(void *opaque,size_t,size_t){
    auto &data=*static_cast<NestedClose *>(opaque);
    data.dispatch_result=job_parallel_for(data.target,1,1,job_serial,nested_close_target,&data);
}
static void nested_lifetime_test(){
    JobPool outer{},target{};
    CHECK(job_pool_open(&outer,{0,1,1,0,0}).status==job_ok);
    CHECK(job_pool_open(&target,{0,1,1,0,0}).status==job_ok);
    NestedClose data{&target,{},{}};
    CHECK(job_parallel_for(&outer,1,1,job_serial,nested_close_outer,&data).status==job_ok&&
          data.dispatch_result.status==job_ok&&data.close_result.status==job_busy&&target.state);
    CHECK(job_pool_close(&target).status==job_ok&&job_pool_close(&outer).status==job_ok);
}
static void nested_test() {
    JobPool pool{};
    CHECK(job_pool_open(&pool, {2, 8, 2, 0, 0}).status == job_ok);
    Nested data{&pool, {}, 0};
    JobStats stats{};
    CHECK(job_parallel_for(&pool, 41, 100, job_parallel, nested_outer, &data, &stats).status == job_ok);
    CHECK(stats.parallel && size_t(data.nested_calls) == stats.ranges);
    for (Probe value : data.cells)
        CHECK(value == 1);
    JobPool other{};
    CHECK(job_pool_open(&other, {1, 4, 1, 0, 0}).status == job_ok);
    data = {&other, {}, 0};
    CHECK(job_parallel_for(&pool, 41, 100, job_parallel, nested_outer, &data, &stats).status == job_ok);
    CHECK(stats.parallel && size_t(data.nested_calls) == stats.ranges);
    for (Probe value : data.cells)
        CHECK(value == 1);
    CHECK(job_pool_close(&other).status == job_ok);
    CHECK(job_pool_close(&pool).status == job_ok);
}

struct Interval {
    size_t begin, end;
};
struct Intervals {
    Interval data[5];
    Probe count;
};
static void record_range(void *opaque, size_t begin, size_t end) {
    auto *intervals = static_cast<Intervals *>(opaque);
    const unsigned i = probe_add(&intervals->count);
    CHECK(i < 5 && begin < end);
    intervals->data[i] = {begin, end};
}
static int compare_intervals(const void *a, const void *b) {
    const auto x = static_cast<const Interval *>(a)->begin;
    const auto y = static_cast<const Interval *>(b)->begin;
    return (x > y) - (x < y);
}
static void overflow_test() {
    JobPool pool{};
    CHECK(job_pool_open(&pool, {2, 5, 1, 2, UINT64_MAX}).status == job_ok);
    Intervals intervals{};
    JobStats stats{};
    CHECK(job_parallel_for(&pool, SIZE_MAX, UINT64_MAX, job_auto, record_range, &intervals, &stats).status ==
          job_ok);
    CHECK(stats.parallel && intervals.count == 5);
    qsort(intervals.data, intervals.count, sizeof(Interval), compare_intervals);
    size_t cursor = 0;
    for (const auto &range : intervals.data) {
        CHECK(range.begin == cursor && range.end > range.begin);
        cursor = range.end;
    }
    CHECK(cursor == SIZE_MAX);
    CHECK(job_pool_close(&pool).status == job_ok);
}

struct Barrier {
    Probe entered;
    Probe release;
    JobPool *pool;
    JobResult result;
    JobStats stats;
};

static void barrier_job(void *opaque, size_t, size_t) {
    auto *data = static_cast<Barrier *>(opaque);
    probe_add(&data->entered);
    while (!probe_load(&data->release))
        t::yield();
}

static void *batch_thread(void *opaque) {
    auto *data = static_cast<Barrier *>(opaque);
    data->result = job_parallel_for(data->pool, 2, 1, job_parallel, barrier_job, data, &data->stats);
    return nullptr;
}

static void busy_and_concurrency_test() {
    JobPool pool{};
    // One worker plus caller and test driver: at most three active threads.
    CHECK(job_pool_open(&pool, {1, 2, 1, 0, 0}).status == job_ok);
    Barrier barrier{0, 0, &pool, {}, {}};
    t::Thread caller{};
    CHECK(t::thread_start(&caller,batch_thread,&barrier) == 0);
    // Both ranges must execute simultaneously before either is allowed to return.
    const auto deadline=ns()+UINT64_C(4000000000);
    while(probe_load(&barrier.entered)!=2&&ns()<deadline)sleep_us(1000);
    CHECK(probe_load(&barrier.entered) == 2);
    CHECK(job_pool_close(&pool).status == job_busy);
    JobStats stats{};
    CHECK(job_parallel_for(&pool, 1, 1, job_serial, barrier_job, &barrier, &stats).status == job_busy);
    probe_store(&barrier.release);
    CHECK(t::thread_join(&caller) == 0);
    CHECK(barrier.result.status == job_ok && barrier.stats.parallel && barrier.stats.caller_ranges == 1 &&
          barrier.stats.worker_ranges == 1);
    CHECK(job_pool_close(&pool).status == job_ok);
}

static void *serial_batch_thread(void *opaque) {
    auto *data = static_cast<Barrier *>(opaque);
    data->result = job_parallel_for(data->pool, 2, 1, job_serial, barrier_job, data, &data->stats);
    return nullptr;
}
static void busy_serial_test() {
    JobPool pool{};
    CHECK(job_pool_open(&pool, {1, 2, 1, 0, 0}).status == job_ok);
    Barrier barrier{0, 0, &pool, {}, {}};
    t::Thread caller{};
    CHECK(t::thread_start(&caller,serial_batch_thread,&barrier) == 0);
    const auto deadline=ns()+UINT64_C(4000000000);
    while(probe_load(&barrier.entered)!=1&&ns()<deadline)sleep_us(1000);
    CHECK(probe_load(&barrier.entered) == 1);
    CHECK(job_pool_close(&pool).status == job_busy &&
          job_parallel_for(&pool, 1, 1, job_parallel, barrier_job, &barrier).status == job_busy);
    probe_store(&barrier.release);
    CHECK(t::thread_join(&caller) == 0 && barrier.result.status == job_ok && !barrier.stats.parallel &&
          barrier.stats.caller_ranges == 1 && barrier.stats.worker_ranges == 0);
    CHECK(job_pool_close(&pool).status == job_ok);
}


struct Kernel {
    uint64_t *out;
    unsigned iterations;
};
static void kernel(void *opaque, size_t begin, size_t end) {
    auto *data = static_cast<Kernel *>(opaque);
    for (size_t i = begin; i < end; ++i) {
        uint64_t x = i ^ 0xa529c75u;
        for (unsigned j = 0; j < data->iterations; ++j) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
        }
        data->out[i] = x;
    }
}

static int compare(const void *a, const void *b) {
    const auto x = *static_cast<const uint64_t *>(a), y = *static_cast<const uint64_t *>(b);
    return (x > y) - (x < y);
}
static void benchmark(JobPool *pool, size_t count, unsigned iterations, const char *label) {
    auto *serial = static_cast<uint64_t *>(malloc(count * sizeof(uint64_t)));
    auto *parallel = static_cast<uint64_t *>(malloc(count * sizeof(uint64_t)));
    CHECK(serial && parallel);
    Kernel s{serial, iterations}, p{parallel, iterations};
    uint64_t times[2][48]{};
    JobStats stats{};
    // Interleave modes and reverse first mode each iteration to reduce drift bias.
    for (size_t sample = 0; sample < 52; ++sample) {
        for (unsigned step = 0; step < 2; ++step) {
            const unsigned mode = (sample + step) % 2;
            const uint64_t before = ns();
            CHECK(job_parallel_for(pool, count, iterations, mode ? job_parallel : job_serial, kernel,
                                   mode ? &p : &s, &stats)
                      .status == job_ok);
            const uint64_t elapsed = ns() - before;
            CHECK(mode ? stats.parallel : !stats.parallel);
            if (sample >= 4)
                times[mode][sample - 4] = elapsed;
        }
        for (size_t i = 0; i < count; ++i)
            CHECK(serial[i] == parallel[i]);
    }
    for (unsigned mode = 0; mode < 2; ++mode) {
        qsort(times[mode], 48, sizeof(uint64_t), compare);
        printf("%s %s: p50 %.3f us p95 %.3f us (%zu items, %u iterations each)\n", label,
               mode ? "parallel" : "serial", times[mode][23] / 1000.0, times[mode][45] / 1000.0, count,
               iterations);
    }
    CHECK(job_parallel_for(pool, count, iterations, job_auto, kernel, &p, &stats).status == job_ok);
    printf("%s auto: %s (%zu ranges; caller %zu, workers %zu)\n", label,
           stats.parallel ? "parallel" : "serial", stats.ranges, stats.caller_ranges, stats.worker_ranges);
    free(serial);
    free(parallel);
}

static void config_prediction_test(){
    const JobConfig cfg{2,12,256,1024,65536};
    CHECK(!job_config_would_parallel(cfg,128,64,job_auto));
    CHECK(!job_config_would_parallel(cfg,1023,64,job_auto));
    CHECK(!job_config_would_parallel(cfg,1024,63,job_auto));
    CHECK(job_config_would_parallel(cfg,1024,64,job_auto));
    CHECK(!job_config_would_parallel(cfg,1024,64,job_serial));
    CHECK(!job_config_would_parallel({2,12,0,0,0},1024,64,job_auto));
    CHECK(!job_config_would_parallel({2,1,1,0,0},1024,64,job_auto));
    CHECK(!job_config_would_parallel({2,SIZE_MAX,1,0,0},1024,64,job_auto));
    CHECK(!job_config_would_parallel(cfg,0,64,job_auto));
    JobPool pool{};CHECK(job_pool_open(&pool,cfg).status==job_ok);
    for(size_t n=1;n<4096;n+=17)for(uint64_t cost=0;cost<128;cost+=7)
        CHECK(job_config_would_parallel(cfg,n,cost,job_auto)==job_would_parallel(&pool,n,cost,job_auto));
    CHECK(job_pool_close(&pool).status==job_ok);
}
static void measured_policy_test() {
    CHECK(job_choose_mode({100, 120, 70, 90, 3}, 10) == job_auto);
    CHECK(job_choose_mode({100, 120, 70, 119, 3}, 10) == job_serial);
    CHECK(job_choose_mode({100, 120, 101, 110, 3}, 0) == job_serial);
    CHECK(job_choose_mode({100, 120, 70, 90, 0}, 10) == job_serial);
    CHECK(job_choose_mode({0, 120, 70, 90, 3}, 10) == job_serial);
    CHECK(job_choose_mode({100, 99, 70, 90, 3}, 10) == job_serial);
    CHECK(job_choose_mode({100, 120, 70, 69, 3}, 10) == job_serial);
    CHECK(job_choose_mode({100, 120, 70, 90, 3}, 100) == job_serial);
    CHECK(job_choose_mode({UINT64_MAX, UINT64_MAX, UINT64_MAX / 2, UINT64_MAX / 2, 1}, 10) == job_auto);
    CHECK(job_choose_mode({UINT64_MAX, UINT64_MAX, UINT64_MAX - 1, UINT64_MAX - 1, 1}, 10) == job_serial);
}
struct ThrowContext {t::ThreadId owner;Probe worker_entered{};uint32_t visits[2]{};};
static void throw_both(void *opaque,size_t begin,size_t end){
    auto &c=*static_cast<ThrowContext *>(opaque);
    for(size_t i=begin;i<end;++i)++c.visits[i];
    if(!t::same_thread(t::current_thread(),c.owner))probe_store(&c.worker_entered);
    else {const auto deadline=ns()+5000000000ull;while(!probe_load(&c.worker_entered)&&ns()<deadline)sleep_us(50);CHECK(probe_load(&c.worker_entered));}
    throw 17;
}
static void throw_one(void *,size_t,size_t){throw 18;}
static void count_failure_range(void *opaque,size_t begin,size_t end){
    auto *v=static_cast<uint32_t *>(opaque);for(size_t i=begin;i<end;++i)++v[i];
}
struct NestedThrow {JobPool *pool;bool caught{};};
static void nested_throw(void *opaque,size_t,size_t){
    auto &c=*static_cast<NestedThrow *>(opaque);JobStats stats{};
    c.caught=job_parallel_for(c.pool,4,1,job_parallel,throw_one,nullptr,&stats).status==job_callback_exception&&
        !stats.parallel&&stats.ranges==1&&stats.failed_ranges==1;
}
static void callback_exception_test(){
    JobPool pool{},other{};
    CHECK(job_pool_open(&pool,{1,8,1,0,0}).status==job_ok&&job_pool_open(&other,{1,8,1,0,0}).status==job_ok);
    JobStats stats{};ThrowContext context{t::current_thread()};
    CHECK(job_parallel_for(&pool,2,1,job_parallel,throw_both,&context,&stats).status==job_callback_exception&&
        stats.parallel&&stats.ranges==2&&stats.worker_ranges==1&&stats.caller_ranges==1&&stats.failed_ranges==2&&
        context.visits[0]==1&&context.visits[1]==1);
    CHECK(job_parallel_for(&pool,1,1,job_serial,throw_one,nullptr,&stats).status==job_callback_exception&&
          !stats.parallel&&stats.failed_ranges==1);
    NestedThrow nested{&other};
    CHECK(job_parallel_for(&pool,1,1,job_serial,nested_throw,&nested,&stats).status==job_ok&&nested.caught&&!stats.failed_ranges);
    CHECK(job_pool_close(&other).status==job_ok);
    uint32_t values[8]{};
    CHECK(job_would_parallel(&pool,8,1,job_parallel)&&
          job_parallel_for(&pool,8,1,job_parallel,count_failure_range,values,&stats).status==job_ok&&stats.parallel&&!stats.failed_ranges);
    for(auto count:values)CHECK(count==1);
    CHECK(job_pool_close(&pool).status==job_ok);
}
int main() {
    callback_exception_test();
    config_prediction_test();
    measured_policy_test();
    ranges_test();
    nested_test();
    nested_lifetime_test();
    overflow_test();
    busy_and_concurrency_test();
    busy_serial_test();
#if defined(VEINGINE_TEST_WRAP_PTHREAD_CREATE)
    partial_startup_failure();
    initial_native_lock_failure();
    admitted_native_sync_failure();
#endif
    JobPool pool{};
    CHECK(job_pool_open(&pool, {3, 32, 16, 512, 16384}).status == job_ok);
    benchmark(&pool, 64, 2, "small");
    benchmark(&pool, 16384, 64, "large");
    CHECK(job_pool_close(&pool).status == job_ok);
    puts("job system: ranges, exact coverage, threshold, contention, nesting, worker counts and teardown "
         "passed");
}
