#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/schedule/schedule.hpp"
#include <stdio.h>
#include <stdlib.h>

using namespace veingine::ecs;
using namespace veingine::schedule;
using namespace veingine::jobs;
using namespace veingine::loop;
static void check(bool result, const char *label) {
    if (!result) {
        fprintf(stderr, "Schedule: %s\n", label);
        exit(1);
    }
}
struct Work {
    EcsComponent write;
    int delta;
    EcsEntity entity;
    uint32_t calls;
    bool lock_checked;
};
static bool update_column(EcsWorld *w, const SystemFrame &f, void *opaque) {
    auto &data = *static_cast<Work *>(opaque);
    if (f.phase != Phase::Fixed || !f.tick)
        return false;
    EcsEntity rejected{};
    EcsComponent impossible{};
    // Lock protects structural mutation even when auto policy selects serial.
    data.lock_checked = ecs_spawn(w, {}, &rejected) == ECS_LIMIT &&
                        ecs_register(w, {0, 1, ECS_ARCHETYPE}, &impossible) == ECS_LIMIT &&
                        ecs_remove(w, data.entity, data.write) == ECS_LIMIT;
    EcsQuery q{};
    if (!data.lock_checked || ecs_query_begin(w, {&data.write, 1}, {}, &q) != ECS_OK)
        return false;
    EcsBatch batch{};
    EcsStatus status{};
    while ((status = ecs_query_next(&q, &batch)) == ECS_OK) {
        size_t stride{};
        auto *values = static_cast<int *>(ecs_batch_column(&batch, data.write, &stride));
        if (!values || stride != sizeof(int))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            values[i] += data.delta;
    }
    ++data.calls;
    return status == ECS_END;
}
struct Verify {
    EcsComponent a, b;
    EcsEntity entity;
    uint32_t checks;
};
static bool verify(EcsWorld *w, const SystemFrame &f, void *opaque) {
    auto &v = *static_cast<Verify *>(opaque);
    ++v.checks;
    if (f.phase != Phase::Fixed || !f.tick)
        return false;
    auto a = static_cast<int *>(ecs_get(w, v.entity, v.a)), b = static_cast<int *>(ecs_get(w, v.entity, v.b));
    return a && b && *a == int(v.checks * 2) && *b == int(v.checks * 3);
}
struct Owner {
    uint32_t updates, renders;
    EcsEntity spawned;
};
static bool owner(EcsWorld *w, const SystemFrame &f, void *opaque) {
    auto &o = *static_cast<Owner *>(opaque);
    if (f.phase == Phase::Update) {
        ++o.updates;
        return o.updates == 1 ? ecs_spawn(w, {}, &o.spawned) == ECS_OK : true;
    }
    if (f.phase == Phase::Render) {
        ++o.renders;
        return ecs_alive(w, o.spawned);
    }
    return false;
}
static bool yes(EcsWorld *, const SystemFrame &, void *) { return true; }
static bool no(EcsWorld *, const SystemFrame &, void *) { return false; }
static uint32_t count_order[3], order_count;
static bool log_order(EcsWorld *, const SystemFrame &, void *opaque) {
    count_order[order_count++] = *static_cast<uint32_t *>(opaque);
    return true;
}
struct IndexedWork {
    uint32_t id;
    uint32_t *order, *count, capacity;
};
static bool log_index(EcsWorld *, const SystemFrame &, void *opaque) {
    auto &work = *static_cast<IndexedWork *>(opaque);
    if (*work.count == work.capacity)
        return false;
    work.order[(*work.count)++] = work.id;
    return true;
}
static void layered_dependencies(EcsWorld *w) {
    constexpr uint32_t width = 8, layers = 8, n = width * layers;
    constexpr uint32_t edge_limit = (layers - 1) * width * width;
    auto *s = schedule_create(w, nullptr, {n + 1, 0, edge_limit + 1});
    uint32_t order[n + 1]{}, count = 0;
    IndexedWork work[n + 1]{};
    SystemId ids[n + 1]{};
    check(s, "create layered graph");
    for (uint32_t i = 0; i < n; ++i) {
        work[i] = {i, order, &count, n + 1};
        check(schedule_add(s, {Phase::Fixed, log_index, work + i, nullptr, 0, true, 0}, ids + i) ==
                  SCHEDULE_OK,
              "register layered system");
    }
    // Reverse-registration layers: every parent in a high-ID layer must
    // finish before each successor in the adjacent low-ID layer.
    for (uint32_t i = width; i < n; i += width)
        for (uint32_t a = i; a < i + width; ++a)
            for (uint32_t b = i - width; b < i; ++b) {
                check(schedule_before(s, ids[a], ids[b]) == SCHEDULE_OK &&
                          schedule_before(s, ids[a], ids[b]) == SCHEDULE_OK,
                      "all edges and duplicate idempotence");
            }
    const LoopTick tick{1, 1, 1};
    const auto bytes = schedule_stats(s).allocated_bytes;
    check(schedule_compile(s) == SCHEDULE_OK && schedule_stats(s).batches == layers &&
              schedule_run(s, {Phase::Fixed, &tick, nullptr, nullptr}) == SCHEDULE_OK && count == n,
          "layered graph compiles to exact dependency barriers");
    for (uint32_t i = 0; i < n; ++i)
        check(order[i] == n - width * (1 + i / width) + i % width, "stable order across reversed layers");
    // A system appended after compilation has its own initialized adjacency
    // head and can depend on the previously final layer.
    count = 0;
    work[n] = {n, order, &count, n + 1};
    check(schedule_add(s, {Phase::Fixed, log_index, work + n, nullptr, 0, true, 0}, ids + n) == SCHEDULE_OK &&
              schedule_before(s, ids[width - 1], ids[n]) == SCHEDULE_OK &&
              schedule_before(s, ids[width - 1], ids[n]) == SCHEDULE_OK &&
              schedule_before(s, ids[n], ids[0]) == SCHEDULE_LIMIT && schedule_compile(s) == SCHEDULE_OK &&
              schedule_stats(s).batches == layers + 1 &&
              schedule_run(s, {Phase::Fixed, &tick, nullptr, nullptr}) == SCHEDULE_OK && count == n + 1 &&
              order[n] == n && schedule_stats(s).allocated_bytes == bytes,
          "recompile appended node and edge capacity without allocation");
    schedule_destroy(s);
}
int main() {
    auto *w = ecs_create({64, 8, 8});
    check(w, "world");
    EcsComponent a{}, b{};
    check(ecs_register(w, {sizeof(int), alignof(int), ECS_ARCHETYPE}, &a) == ECS_OK &&
              ecs_register(w, {sizeof(int), alignof(int), ECS_ARCHETYPE}, &b) == ECS_OK,
          "register");
    EcsEntity entities[32]{};
    const EcsComponent types[]{a, b};
    check(ecs_spawn_many(w, {types, 2}, 32, entities) == ECS_OK, "populate");
    JobPool pool{};
    check(job_pool_open(&pool, {2, 8, 1, 2, 1}).status == job_ok, "workers");
    auto *s = schedule_create(w, &pool, {8, 12, 8});
    check(s, "create");
    Work first{a, 2, entities[0], 0, false}, second{b, 3, entities[0], 0, false};
    Verify v{a, b, entities[0], 0};
    Owner o{};
    Access aw[]{{a, AccessMode::Write}}, bw[]{{b, AccessMode::Write}};
    const Access reads[]{{a, AccessMode::Read}, {b, AccessMode::Read}};
    SystemId sa{}, sb{}, sv{}, su{}, sr{};
    check(schedule_add(s, {Phase::Fixed, update_column, &first, aw, 1, true, 100000}, &sa) == SCHEDULE_OK &&
              schedule_add(s, {Phase::Fixed, update_column, &second, bw, 1, true, 100000}, &sb) ==
                  SCHEDULE_OK &&
              schedule_add(s, {Phase::Fixed, verify, &v, reads, 2, true, 1}, &sv) == SCHEDULE_OK &&
              schedule_add(s, {Phase::Update, owner, &o, nullptr, 0, false, 0}, &su) == SCHEDULE_OK &&
              schedule_add(s, {Phase::Render, owner, &o, nullptr, 0, false, 0}, &sr) == SCHEDULE_OK,
          "register systems");
    aw[0].component = b; // copied access declarations
    check(schedule_before(s, sa, su) == SCHEDULE_INVALID && schedule_compile(s) == SCHEDULE_OK &&
              schedule_stats(s).batches == 4,
          "independent systems share a batch, conflict and phases are barriers");
    const auto bytes = schedule_stats(s).allocated_bytes;
    LoopTick tick{1, 10, 10};
    check(schedule_run(s, {Phase::Fixed, &tick, nullptr, nullptr}) == SCHEDULE_OK, "fixed phase");
    auto stats = schedule_stats(s);
    check(stats.last_parallel_batches == 1 && stats.last_serial_batches == 1 && stats.last_systems == 3 &&
              first.lock_checked && second.lock_checked,
          "actual parallel policy and structure guard");
    LoopState loop{};
    check(loop_init(&loop, {10, 100, 8, 0}, 0) == LOOP_OK &&
              loop_frame(&loop, 30, schedule_callbacks(s)) == LOOP_OK && first.calls == 4 &&
              second.calls == 4 && v.checks == 4 && o.updates == 1 && o.renders == 1 &&
              schedule_stats(s).allocated_bytes == bytes,
          "loop executes ECS schedule fixed/update/render");
    check(ecs_despawn(w, o.spawned) == ECS_OK, "lock released after execution");
    schedule_destroy(s);
    check(job_pool_close(&pool).status == job_ok, "close pool");

    s = schedule_create(w, nullptr, {3, 0, 3});
    SystemId x{}, y{}, z{};
    uint32_t one = 1, two = 2, three = 3;
    check(schedule_add(s, {Phase::Fixed, log_order, &one, nullptr, 0, true, 0}, &x) == SCHEDULE_OK &&
              schedule_add(s, {Phase::Fixed, log_order, &two, nullptr, 0, true, 0}, &y) == SCHEDULE_OK &&
              schedule_add(s, {Phase::Fixed, log_order, &three, nullptr, 0, true, 0}, &z) == SCHEDULE_OK &&
              schedule_before(s, z, x) == SCHEDULE_OK && schedule_before(s, x, y) == SCHEDULE_OK &&
              schedule_compile(s) == SCHEDULE_OK && schedule_stats(s).batches == 3 &&
              schedule_run(s, {Phase::Fixed, &tick, nullptr, nullptr}) == SCHEDULE_OK && order_count == 3 &&
              count_order[0] == 3 && count_order[1] == 1 && count_order[2] == 2,
          "explicit topological order");
    check(schedule_before(s, y, z) == SCHEDULE_OK && schedule_compile(s) == SCHEDULE_CYCLE &&
              schedule_run(s, {Phase::Fixed, &tick, nullptr, nullptr}) == SCHEDULE_UNCOMPILED,
          "cycle rejected, invalid schedule cannot run");
    schedule_destroy(s);
    // An incoming dependency only separates systems in the same current batch.
    s = schedule_create(w, nullptr, {4, 1, 2});
    const Access invalid[]{{UINT32_MAX, AccessMode::Read}};
    SystemId unchanged = UINT32_MAX;
    check(schedule_add(s, {Phase::Fixed, yes, nullptr, invalid, 1, true, 0}, &unchanged) ==
                  SCHEDULE_INVALID &&
              unchanged == UINT32_MAX && schedule_stats(s).systems == 0,
          "invalid access rejected atomically");
    SystemId ids[4]{};
    for (auto &id : ids)
        check(schedule_add(s, {Phase::Fixed, yes, nullptr, nullptr, 0, true, 0}, &id) == SCHEDULE_OK,
              "register unrestricted order test");
    check(schedule_before(s, ids[0], ids[2]) == SCHEDULE_OK &&
              schedule_before(s, ids[0], ids[3]) == SCHEDULE_OK && schedule_compile(s) == SCHEDULE_OK &&
              schedule_stats(s).batches == 2 && schedule_compile(s) == SCHEDULE_OK &&
              schedule_run(s, {Phase::Fixed, &tick, nullptr, nullptr}) == SCHEDULE_OK &&
              schedule_stats(s).last_systems == 4,
          "earlier batch edges don't force another barrier");
    schedule_destroy(s);
    s = schedule_create(w, nullptr, {2, 0, 0});
    check(schedule_add(s, {Phase::Fixed, no, nullptr, nullptr, 0, true, 0}, &x) == SCHEDULE_OK &&
              schedule_add(s, {Phase::Fixed, yes, nullptr, nullptr, 0, false, 0}, &y) == SCHEDULE_OK &&
              schedule_compile(s) == SCHEDULE_OK &&
              schedule_run(s, {Phase::Fixed, &tick, nullptr, nullptr}) == SCHEDULE_STOP &&
              schedule_stats(s).failed_system == x && schedule_stats(s).last_systems == 1 &&
              ecs_lock_structure(w),
          "failed callback stops later batch and releases structural lock");
    ecs_unlock_structure(w);
    schedule_destroy(s);
    layered_dependencies(w);
    ecs_destroy(w);
    puts("Schedule: stable ordering, conflicts, parallel policy, structural lock, phase integration, cycle "
         "and stop passed");
}
