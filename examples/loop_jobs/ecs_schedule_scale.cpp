#include "../benchmark_util.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/jobs/pool.hpp"
#include "veingine/schedule/schedule.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace ecs = veingine::ecs;
namespace jobs = veingine::jobs;
namespace schedule = veingine::schedule;
struct Config {
    uint32_t entities = 100000, samples = 60, warmup = 8, workers = 2, iterations = 16, rare_stride = 10,
             ranges = 8;
};
struct Vec2 {
    float x, z;
};
struct Health {
    float hp, max;
};
struct Cooldown {
    float remain, rate;
};
struct Status {
    uint32_t value;
};
struct Work {
    ecs::EcsComponent ids[2];
    unsigned iterations;
    uint32_t entities;
    bool movement;
    uint64_t workers, ranges;
};
struct Range {
    void *a;
    const void *b;
    unsigned iterations;
    bool movement;
};
struct Bench {
    ecs::EcsWorld *w;
    schedule::Schedule *schedule;
    ecs::EcsEntity *entities;
    ecs::EcsComponent pos, vel, hp, cd, status;
    Work move, combat;
    size_t ecs_bytes, schedule_bytes;
    uint64_t *time;
};
static void check(bool b, const char *label) {
    if (!b) {
        fprintf(stderr, "failure: %s\n", label);
        exit(EXIT_FAILURE);
    }
}

static ecs::EcsComponent reg(ecs::EcsWorld *w, size_t size, size_t align, ecs::EcsStorage storage) {
    ecs::EcsComponent c{};
    check(ecs::ecs_register(w, {size, align, storage}, &c) == ecs::ECS_OK, "reg");
    return c;
}
static void kernel(void *opaque, size_t begin, size_t end) {
    auto &r = *static_cast<Range *>(opaque);
    if (r.movement) {
        auto *p = static_cast<Vec2 *>(r.a);
        auto *v = static_cast<const Vec2 *>(r.b);
        for (size_t i = begin; i < end; ++i) {
            float x = p[i].x, z = p[i].z;
            for (unsigned k = 0; k < r.iterations; ++k) {
                x = x * .99991f + v[i].x * .02f;
                z = z * .99989f + v[i].z * .02f;
            }
            p[i] = {x, z};
        }
    } else {
        auto *cd = static_cast<Cooldown *>(r.a);
        auto *hp = static_cast<const Health *>(r.b);
        for (size_t i = begin; i < end; ++i) {
            float value = cd[i].remain;
            for (unsigned k = 0; k < r.iterations; ++k)
                value = value * .99991f + hp[i].hp * cd[i].rate * .0001f;
            cd[i].remain = value;
        }
    }
}
static bool system(ecs::EcsWorld *w, const schedule::SystemFrame &f, void *opaque) {
    auto &work = *static_cast<Work *>(opaque);
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(w, {work.ids, 2}, {}, &q) != ecs::ECS_OK)
        return false;
    ecs::EcsBatch b{};
    ecs::EcsStatus st{};
    uint32_t count = 0;
    while ((st = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t as{}, bs{};
        Range range{ecs::ecs_batch_column(&b, work.ids[work.movement ? 0 : 1], &as),
                    ecs::ecs_batch_column_const(&b, work.ids[work.movement ? 1 : 0], &bs), work.iterations,
                    work.movement};
        if (!range.a || !range.b || as != (work.movement ? sizeof(Vec2) : sizeof(Cooldown)) ||
            bs != (work.movement ? sizeof(Vec2) : sizeof(Health)))
            return false;
        jobs::JobStats stats{};
        if (f.jobs) {
            if (jobs::job_parallel_for(f.jobs, b.count, work.iterations, jobs::job_auto, kernel, &range,
                                       &stats)
                    .status != jobs::job_ok)
                return false;
            work.workers += stats.worker_ranges;
            work.ranges += stats.ranges;
        } else
            kernel(&range, 0, b.count);
        count += b.count;
    }
    return st == ecs::ECS_END && count == work.entities;
}
static Vec2 initial_velocity(uint32_t i) { return {float(i % 13) * .1f, float(i % 17) * .1f}; }
static Health initial_health(uint32_t i) { return {float(i % 101), 100.f}; }
static float initial_rate(uint32_t i) { return 1.f + float(i % 7) * .1f; }
static void setup(Bench &b, const Config &cfg, jobs::JobPool *pool, bool separate, unsigned iterations) {
    const uint32_t units = cfg.entities, rare = (units - 1) / cfg.rare_stride + 1;
    b.w = ecs::ecs_create({units, 16, 8});
    check(b.w, "world");
    b.entities = static_cast<ecs::EcsEntity *>(malloc(sizeof(ecs::EcsEntity) * units));
    b.time = static_cast<uint64_t *>(malloc(sizeof(uint64_t) * cfg.samples));
    check(b.entities && b.time, "fixture allocations");
    b.pos = reg(b.w, sizeof(Vec2), alignof(Vec2), ecs::ECS_ARCHETYPE);
    b.vel = reg(b.w, sizeof(Vec2), alignof(Vec2), ecs::ECS_ARCHETYPE);
    b.hp = reg(b.w, sizeof(Health), alignof(Health), ecs::ECS_ARCHETYPE);
    b.cd = reg(b.w, sizeof(Cooldown), alignof(Cooldown), ecs::ECS_ARCHETYPE);
    b.status = reg(b.w, sizeof(Status), alignof(Status), ecs::ECS_SPARSE);
    ecs::EcsComponent ids[]{b.pos, b.vel, b.hp, b.cd};
    check(ecs::ecs_reserve(b.w, {ids, 4}, units) == ecs::ECS_OK, "reserve units");
    check(ecs::ecs_spawn_many(b.w, {ids, 4}, units, b.entities) == ecs::ECS_OK, "spawn units");
    check(ecs::ecs_reserve_sparse(b.w, b.status, rare) == ecs::ECS_OK, "sparse reserve");
    check(ecs::ecs_reserve_sparse_range(b.w, b.status, 0, units) == ecs::ECS_OK, "sparse pages");
    for (uint32_t i = 0; i < units; ++i) {
        Vec2 p{float(i % 997), float(i % 619)}, v = initial_velocity(i);
        Health hp = initial_health(i);
        Cooldown cd{float(i % 19), initial_rate(i)};
        check(ecs::ecs_set(b.w, b.entities[i], b.pos, &p) == ecs::ECS_OK &&
                  ecs::ecs_set(b.w, b.entities[i], b.vel, &v) == ecs::ECS_OK &&
                  ecs::ecs_set(b.w, b.entities[i], b.hp, &hp) == ecs::ECS_OK &&
                  ecs::ecs_set(b.w, b.entities[i], b.cd, &cd) == ecs::ECS_OK,
              "initial values");
        if (i % cfg.rare_stride == 0) {
            Status status{i};
            check(ecs::ecs_add(b.w, b.entities[i], b.status, &status) == ecs::ECS_OK, "add status");
        }
    }
    b.move = {{b.pos, b.vel}, iterations, units, true, 0, 0};
    b.combat = {{b.hp, b.cd}, iterations, units, false, 0, 0};
    b.schedule = schedule::schedule_create(b.w, pool, {2, 4, 1});
    check(b.schedule, "schedule");
    const schedule::Access m[]{{b.pos, schedule::AccessMode::Write}, {b.vel, schedule::AccessMode::Read}};
    const schedule::Access c[]{{b.hp, schedule::AccessMode::Read}, {b.cd, schedule::AccessMode::Write}};
    const uint64_t estimated_cost = uint64_t(units) * iterations;
    schedule::SystemId x{}, y{};
    check(schedule::schedule_add(b.schedule,
                                 {schedule::Phase::Fixed, system, &b.move, m, 2, true, estimated_cost},
                                 &x) == schedule::SCHEDULE_OK &&
              schedule::schedule_add(b.schedule,
                                     {schedule::Phase::Fixed, system, &b.combat, c, 2, true, estimated_cost},
                                     &y) == schedule::SCHEDULE_OK,
          "add systems");
    if (separate)
        check(schedule::schedule_before(b.schedule, x, y) == schedule::SCHEDULE_OK, "separate batches");
    check(schedule::schedule_compile(b.schedule) == schedule::SCHEDULE_OK, "compile");
    b.ecs_bytes = ecs::ecs_stats(b.w).allocated_bytes;
    b.schedule_bytes = schedule::schedule_stats(b.schedule).allocated_bytes;
}
// Compare actual typed component bytes across all three independently owned
// worlds, not merely a hash. The hash is printed as a reproducibility aid.
static uint64_t verify(const Bench (&b)[3], const Config &cfg) {
    uint64_t hash = UINT64_C(0xcbf29ce484222325);
    for (uint32_t i = 0; i < cfg.entities; ++i) {
        Vec2 p[3]{};
        Cooldown c[3]{};
        for (uint32_t mode = 0; mode < 3; ++mode) {
            const auto &x = b[mode];
            const auto e = x.entities[i];
            const auto *pos = static_cast<const Vec2 *>(ecs::ecs_get_const(x.w, e, x.pos));
            const auto *cooldown = static_cast<const Cooldown *>(ecs::ecs_get_const(x.w, e, x.cd));
            const auto *status = static_cast<const Status *>(ecs::ecs_get_const(x.w, e, x.status));
            const auto *velocity = static_cast<const Vec2 *>(ecs::ecs_get_const(x.w, e, x.vel));
            const auto *health = static_cast<const Health *>(ecs::ecs_get_const(x.w, e, x.hp));
            const auto expected_velocity = initial_velocity(i);
            const auto expected_health = initial_health(i);
            check(velocity && health && velocity->x == expected_velocity.x &&
                      velocity->z == expected_velocity.z && health->hp == expected_health.hp &&
                      health->max == expected_health.max && cooldown && cooldown->rate == initial_rate(i),
                  "read-only state preserved");
            check(pos && cooldown && isfinite(pos->x) && isfinite(pos->z) && isfinite(cooldown->remain),
                  "finite active state");
            check((status != nullptr) == (i % cfg.rare_stride == 0) && (!status || status->value == i),
                  "sparse membership and payload preserved");
            p[mode] = *pos;
            c[mode] = *cooldown;
        }
        check(!memcmp(p, p + 1, sizeof(Vec2)) && !memcmp(p, p + 2, sizeof(Vec2)) &&
                  !memcmp(c, c + 1, sizeof(Cooldown)) && !memcmp(c, c + 2, sizeof(Cooldown)),
              "serial/parallel exact active state");
        uint32_t fields[4]{};
        static_assert(sizeof(Vec2) + sizeof(Cooldown) == sizeof(fields));
        memcpy(fields, p, sizeof(Vec2));
        memcpy(fields + 2, c, sizeof(Cooldown));
        for (auto v : fields) {
            hash ^= v;
            hash *= UINT64_C(0x100000001b3);
        }
    }
    return hash;
}
static void report(const char *label, Bench &b, const Config &cfg) {
    qsort(b.time, cfg.samples, sizeof(uint64_t), veingine::examples::compare_samples<uint64_t>);
    const auto p50 = b.time[veingine::examples::percentile_index(cfg.samples, 50)];
    const auto p95 = b.time[veingine::examples::percentile_index(cfg.samples, 95)];
    const auto st = schedule::schedule_stats(b.schedule);
    printf("%s: p50/p95 %.3f/%.3f us, ECS bytes=%zu (%.2f/entity), schedule bytes=%zu, "
           "last outer parallel/serial batches=%u/%u, sampled inner worker/ranges=%llu/%llu\n",
           label, p50 / 1000.0, p95 / 1000.0, b.ecs_bytes, double(b.ecs_bytes) / cfg.entities,
           b.schedule_bytes, st.last_parallel_batches, st.last_serial_batches,
           (unsigned long long)(b.move.workers + b.combat.workers),
           (unsigned long long)(b.move.ranges + b.combat.ranges));
}
static void scenario(const Config &cfg, unsigned iterations) {
    jobs::JobPool pool{};
    check(jobs::job_pool_open(&pool, {cfg.workers, cfg.ranges, 1, 2, 1}).status == jobs::job_ok, "workers");
    Bench b[3]{};
    setup(b[0], cfg, nullptr, false, iterations);
    setup(b[1], cfg, &pool, true, iterations);
    setup(b[2], cfg, &pool, false, iterations);
    for (uint32_t i = 0; i < cfg.samples + cfg.warmup; ++i) {
        if (i == cfg.warmup)
            for (auto &x : b)
                x.move.workers = x.move.ranges = x.combat.workers = x.combat.ranges = 0;
        for (uint32_t j = 0; j < 3; ++j) {
            auto &x = b[(i + j) % 3];
            // Fixed synthetic time only: no graphics, real-time pacing or game mechanics.
            constexpr uint64_t step_ns = 16666667;
            veingine::loop::LoopTick tick{i + 1, step_ns, uint64_t(i + 1) * step_ns};
            uint64_t start{}, elapsed{};
            check(veingine::examples::monotonic_ns(&start), "clock");
            const auto result =
                schedule::schedule_run(x.schedule, {schedule::Phase::Fixed, &tick, nullptr, nullptr});
            check(veingine::examples::elapsed_ns(start, &elapsed) && result == schedule::SCHEDULE_OK, "run");
            if (i >= cfg.warmup)
                x.time[i - cfg.warmup] = elapsed;
        }
    }
    const auto checksum = verify(b, cfg);
    printf("%u entities, %u sparse status, %u artificial iterations/entity/system, "
           "%u workers + caller, %u samples + %u warmup, checksum=%llx\n",
           cfg.entities, (cfg.entities - 1) / cfg.rare_stride + 1, iterations, cfg.workers, cfg.samples,
           cfg.warmup, (unsigned long long)checksum);
    const char *names[]{"serial", "inner jobs (separate batches)", "outer jobs (independent systems)"};
    for (uint32_t i = 0; i < 3; ++i) {
        check(ecs::ecs_stats(b[i].w).entities == cfg.entities &&
                  ecs::ecs_stats(b[i].w).allocated_bytes == b[i].ecs_bytes &&
                  schedule::schedule_stats(b[i].schedule).allocated_bytes == b[i].schedule_bytes,
              "entity count and allocated storage remain unchanged");
        report(names[i], b[i], cfg);
        schedule::schedule_destroy(b[i].schedule);
        ecs::ecs_destroy(b[i].w);
        free(b[i].entities);
        free(b[i].time);
    }
    check(jobs::job_pool_close(&pool).status == jobs::job_ok, "close");
}
static void usage(const char *name) {
    printf("Usage: %s [--entities N] [--samples N] [--warmup N] [--workers N] "
           "[--iterations N] [--rare-stride N] [--ranges N]\n"
           "Defaults: 100000 entities, 60 samples, 8 warmups, 2 workers, 16 iterations, "
           "sparse every 10th entity, 8 ranges. Runs cheap (1 iteration) and configured kernels. "
           "Timings are informational, not FPS.\n",
           name);
}
int main(int argc, char **argv) {
    Config cfg{};
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        }
        uint32_t *target = nullptr, limit = 0;
        bool allow_zero = false;
        if (!strcmp(argv[i], "--entities")) {
            target = &cfg.entities;
            limit = 1000000;
        } else if (!strcmp(argv[i], "--samples")) {
            target = &cfg.samples;
            limit = 1000;
        } else if (!strcmp(argv[i], "--warmup")) {
            target = &cfg.warmup;
            limit = 100;
            allow_zero = true;
        } else if (!strcmp(argv[i], "--workers")) {
            target = &cfg.workers;
            limit = 3;
            allow_zero = true;
        } else if (!strcmp(argv[i], "--iterations")) {
            target = &cfg.iterations;
            limit = 256;
        } else if (!strcmp(argv[i], "--rare-stride")) {
            target = &cfg.rare_stride;
            limit = UINT32_MAX;
        } else if (!strcmp(argv[i], "--ranges")) {
            target = &cfg.ranges;
            limit = 1024;
        }
        if (!target || ++i == argc || !veingine::examples::bounded_decimal(argv[i], limit, target) ||
            (!*target && !allow_zero)) {
            usage(argv[0]);
            return 1;
        }
    }
    scenario(cfg, 1);
    if (cfg.iterations != 1)
        scenario(cfg, cfg.iterations);
    return 0;
}
