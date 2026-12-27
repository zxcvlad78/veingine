#include "../benchmark_util.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/jobs/policy.hpp"
#include "veingine/jobs/pool.hpp"
#include "veingine/loop/clock.hpp"
#include "veingine/loop/driver.hpp"
#include "veingine/schedule/schedule.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace veingine::ecs;
using namespace veingine::jobs;
using namespace veingine::loop;
using namespace veingine::schedule;
struct Position {
    float x, y, z;
};
struct Velocity {
    float x, y, z;
};
struct Kernel {
    Position *positions;
    const Velocity *velocities;
    float dt;
    uint32_t iterations;
};
struct Timing {
    uint64_t serial_p50{}, serial_p95{}, parallel_p50{}, parallel_p95{};
    bool choose_parallel{};
};
struct Demo {
    EcsWorld *world{};
    JobPool pool{};
    Schedule *schedule{};
    EcsComponent position{}, velocity{};
    uint32_t count{}, iterations{};
    JobMode light_mode = job_serial, heavy_mode = job_serial;
    uint64_t fixed_ticks{}, updates{}, renders{}, parallel_batches{}, serial_batches{}, worker_ranges{};
    bool failed{};
};
static uint32_t number(const char *text, uint32_t max, bool allow_zero = false) {
    uint32_t value{};
    return veingine::examples::bounded_decimal(text, max, &value) && (value || allow_zero) ? value
                                                                                           : UINT32_MAX;
}
static void light(void *opaque, size_t begin, size_t end) {
    auto &data = *static_cast<Kernel *>(opaque);
    for (size_t i = begin; i < end; ++i) {
        auto &p = data.positions[i];
        const auto &v = data.velocities[i];
        p.x += v.x * data.dt;
        p.y += v.y * data.dt;
        p.z += v.z * data.dt;
    }
}
static void heavy(void *opaque, size_t begin, size_t end) {
    auto &data = *static_cast<Kernel *>(opaque);
    for (size_t i = begin; i < end; ++i) {
        auto &p = data.positions[i];
        const auto &v = data.velocities[i];
        // Example workload: independent bounded nonlinear update.
        for (uint32_t j = 0; j < data.iterations; ++j) {
            p.x += sinf(p.y + v.x) * data.dt;
            p.y += cosf(p.z + v.y) * data.dt;
            p.z += sinf(p.x + v.z) * data.dt;
        }
    }
}
static void reset(Position *p, Velocity *v, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        p[i] = {float(i % 31) * .01f, float(i % 53) * .01f, float(i % 73) * .01f};
        if (v)
            v[i] = {.1f, .2f, .3f};
    }
}
// Calibrate on scratch data (never execute real simulation side effects twice).
// Require both median and tail to beat serial by the caller's margin.
static bool calibrate(JobPool *pool, uint32_t count, uint32_t iterations, JobRangeFn fn, float dt,
                      uint32_t margin, Timing *out) {
    auto *serial = static_cast<Position *>(malloc(size_t(count) * sizeof(Position)));
    auto *parallel = static_cast<Position *>(malloc(size_t(count) * sizeof(Position)));
    auto *vel = static_cast<Velocity *>(malloc(size_t(count) * sizeof(Velocity)));
    bool ok = false;
    do {
        if (!serial || !parallel || !vel)
            break;
        constexpr unsigned warmup = 3, samples = 15;
        uint64_t a[samples]{}, b[samples]{};
        size_t worker_ranges = 0;
        bool passed = true;
        for (unsigned run = 0; run < warmup + samples; ++run) {
            reset(serial, vel, count);
            reset(parallel, nullptr, count);
            Kernel kernels[] = {{serial, vel, dt, iterations}, {parallel, vel, dt, iterations}};
            uint64_t duration[2]{};
            for (unsigned pass = 0; pass < 2; ++pass) {
                // Alternate order so one path does not always get a warmer cache.
                const unsigned k = (run + pass) % 2;
                JobStats stats{};
                uint64_t start{};
                const JobMode mode = k ? job_parallel : job_serial;
                if (!veingine::examples::monotonic_ns(&start) ||
                    job_parallel_for(pool, count, iterations ? iterations : 1, mode, fn, &kernels[k], &stats)
                            .status != job_ok ||
                    !veingine::examples::elapsed_ns(start, &duration[k])) {
                    passed = false;
                    break;
                }
                if (k && run >= warmup)
                    worker_ranges += stats.worker_ranges;
            }
            if (!passed || memcmp(serial, parallel, size_t(count) * sizeof(Position)) != 0) {
                passed = false;
                break;
            }
            if (run >= warmup) {
                a[run - warmup] = duration[0];
                b[run - warmup] = duration[1];
            }
        }
        if (!passed)
            break;
        qsort(a, samples, sizeof(uint64_t), veingine::examples::compare_samples<uint64_t>);
        qsort(b, samples, sizeof(uint64_t), veingine::examples::compare_samples<uint64_t>);
        const size_t p50 = veingine::examples::percentile_index(samples, 50),
                     p95 = veingine::examples::percentile_index(samples, 95);
        *out = {a[p50], a[p95], b[p50], b[p95], false};
        out->choose_parallel =
            job_choose_mode({a[p50], a[p95], b[p50], b[p95], worker_ranges}, margin) ==
            job_auto;
        ok = true;
    } while (false);
    free(serial);
    free(parallel);
    free(vel);
    return ok;
}
static bool dispatch(Demo &d, EcsBatch &batch, JobRangeFn fn, JobMode mode, float dt, uint32_t iterations) {
    size_t ps = 0, vs = 0;
    auto *p = static_cast<Position *>(ecs_batch_column(&batch, d.position, &ps));
    auto *v = static_cast<const Velocity *>(ecs_batch_column_const(&batch, d.velocity, &vs));
    if (!p || !v || ps != sizeof(Position) || vs != sizeof(Velocity))
        return false;
    Kernel kernel{p, v, dt, iterations};
    JobStats stats{};
    if (job_parallel_for(&d.pool, batch.count, iterations ? iterations : 1, mode, fn, &kernel, &stats)
            .status != job_ok)
        return false;
    if (stats.parallel)
        ++d.parallel_batches;
    else
        ++d.serial_batches;
    d.worker_ranges += stats.worker_ranges;
    return true; // synchronous barrier: no ECS structural mutation while ranges execute
}
static bool fixed(EcsWorld *, const SystemFrame &frame, void *opaque) {
    const auto *tick = frame.tick;
    auto &d = *static_cast<Demo *>(opaque);
    EcsQuery query{};
    const EcsComponent ids[]{d.position, d.velocity};
    if (ecs_query_begin(d.world, {ids, 2}, {}, &query) != ECS_OK)
        return false;
    EcsBatch batch{};
    EcsStatus status;
    uint32_t seen = 0;
    const float dt = float(double(tick->step_ns) / 1e9);
    while ((status = ecs_query_next(&query, &batch)) == ECS_OK) {
        if (!dispatch(d, batch, light, d.light_mode, dt, 0) ||
            !dispatch(d, batch, heavy, d.heavy_mode, dt, d.iterations)) {
            d.failed = true;
            return false;
        }
        seen += batch.count;
    }
    if (status != ECS_END || seen != d.count) {
        d.failed = true;
        return false;
    }
    ++d.fixed_ticks;
    return true;
}
static bool update(EcsWorld *, const SystemFrame &system_frame, void *opaque) {
    const auto *frame = system_frame.frame;
    auto &d = *static_cast<Demo *>(opaque);
    if (frame->delta_ns == 0 && frame->raw_delta_ns != 0) {
        d.failed = true;
        return false;
    }
    ++d.updates;
    return true;
}
static bool render(EcsWorld *, const SystemFrame &system_frame, void *opaque) {
    const auto *frame = system_frame.frame;
    auto &d = *static_cast<Demo *>(opaque);
    if (!isfinite(frame->alpha) || frame->alpha < 0 || frame->alpha >= 1) {
        d.failed = true;
        return false;
    }
    ++d.renders;
    return true;
}
static void print_timing(const char *name, const Timing &t) {
    printf("%s: serial p50/p95 %.3f/%.3f ms; candidate parallel %.3f/%.3f ms; chosen %s\n", name,
           t.serial_p50 / 1e6, t.serial_p95 / 1e6, t.parallel_p50 / 1e6, t.parallel_p95 / 1e6,
           t.choose_parallel ? "auto-parallel" : "serial");
}
int main(int argc, char **argv) {
    uint32_t count = 10000, frames = 60, workers = 3, grain = 512, iterations = 8, margin = 10;
    bool realtime = false;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--realtime"))
            realtime = true;
        else if (!strcmp(argv[i], "--entities") && i + 1 < argc)
            count = number(argv[++i], 1000000);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = number(argv[++i], 10000);
        else if (!strcmp(argv[i], "--workers") && i + 1 < argc)
            workers = number(argv[++i], 3, true);
        else if (!strcmp(argv[i], "--grain") && i + 1 < argc)
            grain = number(argv[++i], 1000000);
        else if (!strcmp(argv[i], "--iterations") && i + 1 < argc)
            iterations = number(argv[++i], 64);
        else if (!strcmp(argv[i], "--margin-percent") && i + 1 < argc)
            margin = number(argv[++i], 99, true);
        else
            return 2;
    }
    if (count == UINT32_MAX || frames == UINT32_MAX || workers == UINT32_MAX || grain == UINT32_MAX ||
        iterations == UINT32_MAX || margin == UINT32_MAX)
        return 2;
    Demo d{};
    d.count = count;
    d.iterations = iterations;
    d.world = ecs_create({count, 2, 2});
    auto *entities = static_cast<EcsEntity *>(malloc(size_t(count) * sizeof(EcsEntity)));
    bool ok = false;
    do {
        if (!d.world || !entities)
            break;
        const JobConfig jobs{workers, size_t(workers + 1) * 4, grain, size_t(grain) * 2, uint64_t(grain) * 2};
        if (job_pool_open(&d.pool, jobs).status != job_ok)
            break;
        if (ecs_register(d.world, {sizeof(Position), alignof(Position), ECS_ARCHETYPE}, &d.position) !=
                ECS_OK ||
            ecs_register(d.world, {sizeof(Velocity), alignof(Velocity), ECS_ARCHETYPE}, &d.velocity) !=
                ECS_OK)
            break;
        const EcsComponent ids[]{d.position, d.velocity};
        const EcsTypes types{ids, 2};
        if (ecs_reserve(d.world, types, count) != ECS_OK ||
            ecs_spawn_many(d.world, types, count, entities) != ECS_OK)
            break;
        EcsQuery init{};
        EcsBatch batch{};
        if (ecs_query_begin(d.world, types, {}, &init) != ECS_OK || ecs_query_next(&init, &batch) != ECS_OK ||
            batch.count != count)
            break;
        auto *p = static_cast<Position *>(ecs_batch_column(&batch, d.position, nullptr));
        auto *v = static_cast<Velocity *>(ecs_batch_column(&batch, d.velocity, nullptr));
        if (!p || !v)
            break;
        reset(p, v, count);
        constexpr uint64_t step_ns = 16666667;
        const float dt = float(double(step_ns) / 1e9);
        Timing light_time{}, heavy_time{};
        if (!calibrate(&d.pool, count, 0, light, dt, margin, &light_time) ||
            !calibrate(&d.pool, count, iterations, heavy, dt, margin, &heavy_time))
            break;
        d.light_mode = light_time.choose_parallel ? job_auto : job_serial;
        d.heavy_mode = heavy_time.choose_parallel ? job_auto : job_serial;
        print_timing("light memory-bound", light_time);
        print_timing("nonlinear compute", heavy_time);
        LoopState loop{};
        LoopConfig config{step_ns, step_ns * 4, 4, realtime ? step_ns : 0};
        d.schedule = schedule_create(d.world, &d.pool, {3, 2, 0});
        const Access access[]{{d.position, AccessMode::Write}, {d.velocity, AccessMode::Read}};
        SystemId id{};
        if (!d.schedule ||
            schedule_add(d.schedule, {Phase::Fixed, fixed, &d, access, 2, true, count}, &id) != SCHEDULE_OK ||
            schedule_add(d.schedule, {Phase::Update, update, &d, nullptr, 0, false, 0}, &id) != SCHEDULE_OK ||
            schedule_add(d.schedule, {Phase::Render, render, &d, nullptr, 0, false, 0}, &id) != SCHEDULE_OK ||
            schedule_compile(d.schedule) != SCHEDULE_OK)
            break;
        const LoopCallbacks callbacks = schedule_callbacks(d.schedule);
        uint64_t tick = 1000;
        if (realtime && !loop_monotonic_now(nullptr, &tick))
            break;
        const uint64_t start = tick;
        if (loop_init(&loop, config, tick) != LOOP_OK)
            break;
        const auto bytes = ecs_stats(d.world).allocated_bytes;
        bool ran = true;
        if (realtime) {
            const LoopDriver driver{nullptr, loop_monotonic_now, loop_sleep_until};
            ran = loop_run(&loop, driver, callbacks, frames) == LOOP_OK;
        } else {
            for (uint32_t frame = 0; frame < frames; ++frame) {
                // Deliberately jitter a synthetic render cadence without changing physics step.
                tick += frame % 2 ? step_ns + step_ns / 2 : step_ns - step_ns / 2;
                if (loop_frame(&loop, tick, callbacks) != LOOP_OK) {
                    ran = false;
                    break;
                }
            }
        }
        if (!ran || d.failed || (!realtime && d.fixed_ticks != (tick - start) / step_ns) ||
            d.fixed_ticks != loop.stats.ticks || d.updates != frames || d.renders != frames ||
            ecs_stats(d.world).allocated_bytes != bytes)
            break;
        double checksum = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const auto *pos = static_cast<const Position *>(ecs_get_const(d.world, entities[i], d.position));
            if (!pos || !isfinite(pos->x) || !isfinite(pos->y) || !isfinite(pos->z)) {
                ran = false;
                break;
            }
            checksum += pos->x + pos->y + pos->z;
        }
        if (!ran)
            break;
        printf("Loop %u frames, %llu fixed ticks, %llu serial/%llu parallel batches, %llu worker ranges; %u "
               "workers + caller; checksum %.6f; ECS bytes %zu unchanged\n",
               frames, (unsigned long long)d.fixed_ticks, (unsigned long long)d.serial_batches,
               (unsigned long long)d.parallel_batches, (unsigned long long)d.worker_ranges, workers, checksum,
               bytes);
        ok = true;
    } while (false);
    if(d.pool.state&&job_pool_close(&d.pool).status!=job_ok){
        fprintf(stderr,"Loop/jobs example: job pool close failed; refusing world destruction\n");abort();
    }
    schedule_destroy(d.schedule);
    ecs_destroy(d.world);
    free(entities);
    if (!ok)
        fprintf(stderr, "Loop/jobs ECS example failed\n");
    return ok ? 0 : 1;
}
