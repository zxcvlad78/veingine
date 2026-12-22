#include "veingine/ecs.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

using namespace veingine;

static void check(bool valid, const char *description) {
    if (!valid) {
        fprintf(stderr, "ECS: %s\n", description);
        exit(1);
    }
}
static EcsComponent component(EcsWorld *w, size_t size, size_t alignment, EcsStorage storage) {
    EcsComponent id{};
    check(ecs_register(w, {size, alignment, storage}, &id) == ECS_OK, "register component");
    return id;
}
static bool same(EcsEntity a, EcsEntity b) { return a.index == b.index && a.generation == b.generation; }
static bool same_stats(EcsStats a, EcsStats b) {
    return a.entities == b.entities && a.components == b.components && a.archetypes == b.archetypes &&
           a.allocated_bytes == b.allocated_bytes;
}
struct alignas(32) Position {
    int xyz[8];
};
struct Value {
    int n;
};

static void lifecycle() {
    check(!ecs_create({0, 1, 1}) && !ecs_create({1, 65, 1}) && !ecs_create({1, 1, 0}), "invalid world caps");
    auto *w = ecs_create({128, 16, 32});
    check(w, "create world");
    EcsComponent pos = component(w, sizeof(Position), alignof(Position), ECS_ARCHETYPE);
    EcsComponent val = component(w, sizeof(Value), alignof(Value), ECS_ARCHETYPE);
    EcsComponent tag = component(w, 0, 1, ECS_ARCHETYPE);
    EcsComponent sparse = component(w, sizeof(Position), alignof(Position), ECS_SPARSE);
    EcsComponent marker = component(w, 0, 1, ECS_SPARSE);
    EcsMask p = ecs_bit(pos), v = ecs_bit(val), s = ecs_bit(sparse), m = ecs_bit(marker);
    EcsStats before = ecs_stats(w);
    check(ecs_reserve(w, p, 16) == ECS_OK && ecs_reserve_sparse(w, sparse, 16) == ECS_OK, "reserve");
    check(ecs_stats(w).allocated_bytes > before.allocated_bytes, "reserved memory tracked");
    EcsEntity entities[8]{};
    check(ecs_spawn_many(w, p, 8, entities) == ECS_OK, "bulk spawn");
    for (int i = 0; i < 8; ++i) {
        auto *value = static_cast<Position *>(ecs_get(w, entities[i], pos));
        check(value && reinterpret_cast<uintptr_t>(value) % alignof(Position) == 0 && value->xyz[0] == 0,
              "aligned zero spawn");
        Position data{};
        data.xyz[0] = i + 10;
        check(ecs_set(w, entities[i], pos, &data) == ECS_OK, "set position");
    }
    const EcsEntity a = entities[2], b = entities[7];
    Position initial{};
    initial.xyz[0] = 77;
    auto *unchanged = ecs_get(w, a, pos);
    uint32_t count = ecs_stats(w).archetypes;
    check(ecs_add(w, a, sparse, &initial) == ECS_OK && ecs_add(w, a, marker, nullptr) == ECS_OK,
          "add sparse rows and tag");
    check(ecs_get(w, a, pos) == unchanged && ecs_stats(w).archetypes == count, "sparse add does not migrate");
    check(ecs_has(w, a, marker) && !ecs_get(w, a, marker), "sparse tag");
    check(reinterpret_cast<uintptr_t>(ecs_get(w, a, sparse)) % alignof(Position) == 0, "aligned sparse");
    Value input{99};
    check(ecs_add(w, a, val, &input) == ECS_OK && ecs_add(w, a, tag, nullptr) == ECS_OK, "migrate add");
    check(static_cast<Position *>(ecs_get(w, a, pos))->xyz[0] == 12 &&
              static_cast<Value *>(ecs_get(w, a, val))->n == 99 &&
              static_cast<Position *>(ecs_get(w, a, sparse))->xyz[0] == 77 && ecs_has(w, a, tag),
          "migration preserves shared table and sparse values");
    check(static_cast<Position *>(ecs_get(w, b, pos))->xyz[0] == 17, "swap-popped location updated");
    check(ecs_add(w, a, val, &input) == ECS_EXISTS, "duplicate add");
    check(ecs_remove(w, a, tag) == ECS_OK && ecs_remove(w, a, val) == ECS_OK, "migrate remove");
    check(static_cast<Position *>(ecs_get(w, a, pos))->xyz[0] == 12 && !ecs_has(w, a, val),
          "remove preserves common column");
    check(ecs_add(w, b, sparse, &initial) == ECS_OK, "second sparse row");
    check(ecs_remove(w, a, sparse) == ECS_OK && ecs_has(w, b, sparse) &&
              static_cast<Position *>(ecs_get(w, b, sparse))->xyz[0] == 77,
          "sparse swap-pop repaired");
    check(ecs_add(w, a, sparse, &initial) == ECS_OK, "sparse row reuse");

    EcsQuery q{};
    EcsBatch batch{};
    check(ecs_query_begin(w, p, 0, &q) == ECS_OK, "table query");
    check(ecs_query_next(&q, &batch) == ECS_OK && batch.count == 8, "contiguous archetype batch");
    size_t stride{};
    auto *column = static_cast<Position *>(ecs_batch_column(&batch, pos, &stride));
    check(column && stride == sizeof(Position), "column contiguous stride");
    for (uint32_t i = 0; i < batch.count; ++i)
        check(&column[i] == ecs_get(w, batch.entities[i], pos), "batch pointer matches entity location");
    check(!ecs_batch_column(&batch, sparse, &stride), "sparse cannot expose noncontiguous column");
    check(ecs_set(w, a, pos, &initial) == ECS_OK && ecs_batch_column(&batch, pos, nullptr) == column,
          "non-structural set leaves batch valid");
    check(ecs_query_next(&q, &batch) == ECS_END, "table query end");
    check(ecs_query_begin(w, s, 0, &q) == ECS_OK && ecs_query_next(&q, &batch) == ECS_OK &&
              batch.count == 2 && batch.sparse_driver == sparse,
          "pure sparse contiguous batch");
    auto *sparse_column = static_cast<Position *>(ecs_batch_column(&batch, sparse, &stride));
    check(sparse_column && stride == sizeof(Position) && !ecs_batch_column(&batch, pos, nullptr),
          "pure sparse column and unrelated noncontiguous rejection");
    for (uint32_t i = 0; i < batch.count; ++i)
        check(&sparse_column[i] == ecs_get(w, batch.entities[i], sparse) && sparse_column[i].xyz[0] == 77,
              "pure sparse dense pointer");
    EcsBatch forged = batch;
    forged.count++;
    check(!ecs_batch_column(&forged, sparse, nullptr), "forged sparse span rejected");
    EcsBatch sparse_old = batch;
    check(ecs_query_next(&q, &batch) == ECS_END, "pure sparse end");
    check(ecs_query_begin(w, p | s | m, v, &q) == ECS_OK && q.sparse_driver == marker,
          "smallest required sparse pool");
    check(ecs_query_next(&q, &batch) == ECS_OK && batch.count == 1 && same(batch.entities[0], a) &&
              static_cast<Position *>(ecs_batch_column(&batch, sparse, &stride))->xyz[0] == 77 &&
              stride == sizeof(Position),
          "sparse singleton batch");
    check(ecs_query_next(&q, &batch) == ECS_END, "sparse query complete");
    check(ecs_query_begin(w, p, s, &q) == ECS_OK, "sparse-excluded query");
    uint32_t accepted = 0;
    while (ecs_query_next(&q, &batch) == ECS_OK) {
        accepted += batch.count;
        for (uint32_t i = 0; i < batch.count; ++i)
            check(!ecs_has(w, batch.entities[i], sparse), "excluded filtered");
    }
    check(accepted == 6, "excluded sparse matches");
    check(ecs_query_begin(w, 0, 0, &q) == ECS_OK && ecs_query_next(&q, &batch) == ECS_OK, "unfiltered query");
    check(ecs_remove(w, a, marker) == ECS_OK && !ecs_batch_column(&batch, pos, nullptr) &&
              ecs_query_next(&q, &batch) == ECS_STALE && !ecs_batch_column(&sparse_old, sparse, nullptr),
          "structural query invalidation");
    check(ecs_query_begin(w, p, p, &q) == ECS_INVALID, "contradictory query");
    check(ecs_query_begin(w, ecs_bit(63), 0, &q) == ECS_INVALID, "unregistered mask");
    check(ecs_despawn(w, a) == ECS_OK && !ecs_alive(w, a) && !ecs_has(w, a, sparse) &&
              ecs_despawn(w, a) == ECS_INVALID,
          "despawn stale handle");
    EcsEntity reused{};
    check(ecs_spawn(w, 0, &reused) == ECS_OK && reused.index == a.index &&
              reused.generation != a.generation && !ecs_has(w, reused, sparse) && !ecs_has(w, reused, pos),
          "reuse clears all components");
    check(ecs_add(w, a, val, &input) == ECS_INVALID, "stale handle cannot mutate reused entity");
    ecs_destroy(w);
}

static void limits() {
    auto *w = ecs_create({2, 64, 2});
    check(w, "limit world");
    EcsStats original = ecs_stats(w);
    EcsComponent rejected = UINT32_MAX; // Rejected registrations leave the caller output unchanged.
    check(ecs_register(w, {0, 8, ECS_ARCHETYPE}, &rejected) == ECS_INVALID &&
              ecs_register(w, {4, 3, ECS_ARCHETYPE}, &rejected) == ECS_INVALID &&
              ecs_register(w, {SIZE_MAX, 2, ECS_SPARSE}, &rejected) == ECS_INVALID &&
              same_stats(original, ecs_stats(w)) && rejected == UINT32_MAX,
          "descriptor errors atomic");
    EcsComponent ids[64]{};
    for (uint32_t i = 0; i < 64; ++i)
        ids[i] = component(w, 0, 1, ECS_ARCHETYPE);
    EcsStats full = ecs_stats(w);
    check(ids[63] == 63 && ecs_bit(63) == (UINT64_C(1) << 63) && !ecs_bit(64),
          "explicit 64-bit component capacity");
    check(ecs_register(w, {0, 1, ECS_ARCHETYPE}, &rejected) == ECS_LIMIT && same_stats(full, ecs_stats(w)),
          "component cap rollback");
    EcsEntity entities[2]{};
    EcsMask mask = ecs_bit(ids[63]);
    check(ecs_reserve(w, mask, 2) == ECS_OK && ecs_spawn_many(w, mask, 2, entities) == ECS_OK,
          "max entity and archetype fill");
    EcsStats cap = ecs_stats(w);
    EcsQuery q{};
    EcsBatch batch{};
    check(ecs_query_begin(w, mask, 0, &q) == ECS_OK, "query before failed mutations");
    EcsEntity extra{99, 99};
    check(ecs_spawn(w, mask, &extra) == ECS_LIMIT && extra.index == 99 &&
              ecs_reserve(w, mask, 3) == ECS_LIMIT && ecs_reserve(w, ecs_bit(ids[0]), 1) == ECS_LIMIT &&
              ecs_add(w, entities[0], ids[0], nullptr) == ECS_LIMIT && same_stats(cap, ecs_stats(w)) &&
              ecs_has(w, entities[0], ids[63]) && !ecs_has(w, entities[0], ids[0]),
          "entity/archetype limit rollback");
    check(ecs_query_next(&q, &batch) == ECS_OK && batch.count == 2, "failed mutations preserve query");
    ecs_destroy(w);

    w = ecs_create({2, 2, 2});
    check(w, "overflow world");
    EcsComponent large = component(w, SIZE_MAX / 2 + 1, 1, ECS_ARCHETYPE);
    cap = ecs_stats(w);
    check(ecs_reserve(w, ecs_bit(large), 2) == ECS_MEMORY && same_stats(cap, ecs_stats(w)),
          "column size overflow rolled back");
    ecs_destroy(w);
}

static uint32_t random_state = 0x12345678;
static uint32_t random_u32() {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}
struct Model {
    bool alive;
    EcsEntity entity;
    EcsMask mask;
    int values[6];
};
static void stress() {
    constexpr uint32_t cap = 128, components = 6, rounds = 20000;
    auto *w = ecs_create({cap, components, 16});
    check(w, "stress world");
    for (uint32_t i = 0; i < components; ++i)
        check(component(w, sizeof(int), alignof(int), i < 4 ? ECS_ARCHETYPE : ECS_SPARSE) == i,
              "component order");
    Model model[cap]{};
    uint32_t alive = 0;
    for (uint32_t round = 0; round < rounds; ++round) {
        uint32_t id = random_u32() % cap, op = random_u32() % 5, c = random_u32() % components;
        auto &m = model[id];
        if (op == 0 && alive < cap) {
            EcsEntity e{};
            EcsMask mask = random_u32() & 15;
            check(ecs_spawn(w, mask, &e) == ECS_OK && !model[e.index].alive, "random spawn");
            model[e.index] = {true, e, mask, {}};
            ++alive;
        } else if (m.alive) {
            int value = static_cast<int>(random_u32() & 65535);
            EcsMask bit = ecs_bit(c);
            if (op == 1) {
                EcsStatus status = ecs_add(w, m.entity, c, &value);
                check(status == ((m.mask & bit) ? ECS_EXISTS : ECS_OK), "random add");
                if (!(m.mask & bit)) {
                    m.mask |= bit;
                    m.values[c] = value;
                }
            } else if (op == 2) {
                EcsStatus status = ecs_remove(w, m.entity, c);
                check(status == ((m.mask & bit) ? ECS_OK : ECS_NOT_FOUND), "random remove");
                m.mask &= ~bit;
            } else if (op == 3) {
                EcsStatus status = ecs_set(w, m.entity, c, &value);
                check(status == ((m.mask & bit) ? ECS_OK : ECS_NOT_FOUND), "random set");
                if (m.mask & bit)
                    m.values[c] = value;
            } else if (op == 4) {
                check(ecs_despawn(w, m.entity) == ECS_OK && !ecs_alive(w, m.entity), "random despawn");
                m.alive = false;
                --alive;
            }
        }
        check(ecs_stats(w).entities == alive, "random population");
        if (round % 13 == 0) {
            EcsMask required = random_u32() & 63, excluded = (random_u32() & 63) & ~required;
            EcsQuery q{};
            EcsBatch b{};
            bool seen[cap]{};
            check(ecs_query_begin(w, required, excluded, &q) == ECS_OK, "random begin");
            EcsStatus status{};
            while ((status = ecs_query_next(&q, &b)) == ECS_OK) {
                for (uint32_t i = 0; i < b.count; ++i) {
                    const auto e = b.entities[i];
                    const auto &r = model[e.index];
                    check(!seen[e.index] && r.alive && same(r.entity, e) && (r.mask & required) == required &&
                              !(r.mask & excluded),
                          "random query correct and unique");
                    seen[e.index] = true;
                }
            }
            check(status == ECS_END, "random query end");
            for (uint32_t i = 0; i < cap; ++i) {
                const auto &r = model[i];
                check(seen[i] == (r.alive && (r.mask & required) == required && !(r.mask & excluded)),
                      "random query complete");
                if (!r.alive)
                    continue;
                check(ecs_alive(w, r.entity), "random alive");
                for (uint32_t j = 0; j < components; ++j) {
                    bool present = r.mask & ecs_bit(j);
                    const auto *v = static_cast<const int *>(ecs_get_const(w, r.entity, j));
                    check(ecs_has(w, r.entity, j) == present && (!!v) == present && (!v || *v == r.values[j]),
                          "random entity value");
                }
            }
        }
    }
    ecs_destroy(w);
}

struct Vec3 {
    float x, y, z;
};
static uint64_t now_ns() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0, "clock");
    return static_cast<uint64_t>(t.tv_sec) * 1000000000 + t.tv_nsec;
}
static uint64_t percentile(uint64_t *samples, uint32_t count, uint32_t percentile_value) {
    for (uint32_t i = 1; i < count; ++i) {
        uint64_t value = samples[i];
        uint32_t j = i;
        while (j && samples[j - 1] > value) {
            samples[j] = samples[j - 1];
            --j;
        }
        samples[j] = value;
    }
    return samples[(count * percentile_value + 99) / 100 - 1];
}
static void benchmark() {
    constexpr uint32_t count = 50000, sparse_count = count / 10, rounds = 31, warmup = 5;
    auto *w = ecs_create({count, 3, 3});
    check(w, "benchmark world");
    auto p = component(w, sizeof(Vec3), alignof(Vec3), ECS_ARCHETYPE);
    auto v = component(w, sizeof(Vec3), alignof(Vec3), ECS_ARCHETYPE);
    auto s = component(w, sizeof(Vec3), alignof(Vec3), ECS_SPARSE);
    EcsMask mask = ecs_bit(p) | ecs_bit(v);
    auto *entities = static_cast<EcsEntity *>(malloc(sizeof(EcsEntity) * count));
    check(entities && ecs_reserve(w, mask, count) == ECS_OK &&
              ecs_reserve_sparse(w, s, sparse_count) == ECS_OK,
          "benchmark reserve");
    check(ecs_spawn_many(w, mask, count, entities) == ECS_OK, "benchmark bulk spawn");
    Vec3 velocity{1, 2, 3};
    for (uint32_t i = 0; i < count; ++i) {
        check(ecs_set(w, entities[i], v, &velocity) == ECS_OK, "benchmark velocity");
        if (i % 10 == 0)
            check(ecs_add(w, entities[i], s, &velocity) == ECS_OK, "benchmark sparse marker");
    }
    uint64_t table_ns[rounds]{}, sparse_ns[rounds]{}, pool_ns[rounds]{};
    size_t allocated = ecs_stats(w).allocated_bytes;
    for (uint32_t round = 0; round < rounds + warmup; ++round) {
        EcsQuery q{};
        EcsBatch b{};
        uint32_t visited = 0;
        uint64_t start = now_ns();
        check(ecs_query_begin(w, mask, 0, &q) == ECS_OK, "benchmark table query");
        while (ecs_query_next(&q, &b) == ECS_OK) {
            auto *positions = static_cast<Vec3 *>(ecs_batch_column(&b, p, nullptr));
            auto *velocities = static_cast<Vec3 *>(ecs_batch_column(&b, v, nullptr));
            for (uint32_t i = 0; i < b.count; ++i) {
                positions[i].x += velocities[i].x;
                positions[i].y += velocities[i].y;
                positions[i].z += velocities[i].z;
            }
            visited += b.count;
        }
        if (round >= warmup)
            table_ns[round - warmup] = now_ns() - start;
        check(visited == count, "benchmark table population");
        visited = 0;
        start = now_ns();
        check(ecs_query_begin(w, mask | ecs_bit(s), 0, &q) == ECS_OK, "benchmark sparse query");
        while (ecs_query_next(&q, &b) == ECS_OK) {
            auto *position = static_cast<Vec3 *>(ecs_batch_column(&b, p, nullptr));
            position->x += 1;
            visited += b.count;
        }
        if (round >= warmup)
            sparse_ns[round - warmup] = now_ns() - start;
        check(visited == sparse_count, "benchmark sparse population");
        visited = 0;
        start = now_ns();
        check(ecs_query_begin(w, ecs_bit(s), 0, &q) == ECS_OK, "benchmark dense sparse query");
        while (ecs_query_next(&q, &b) == ECS_OK) {
            auto *values = static_cast<Vec3 *>(ecs_batch_column(&b, s, nullptr));
            for (uint32_t i = 0; i < b.count; ++i)
                values[i].x += 1;
            visited += b.count;
        }
        if (round >= warmup)
            pool_ns[round - warmup] = now_ns() - start;
        check(visited == sparse_count, "benchmark dense sparse population");
    }
    check(ecs_stats(w).allocated_bytes == allocated, "query memory unchanged");
    check(static_cast<Vec3 *>(ecs_get(w, entities[0], p))->x == 2 * (rounds + warmup) &&
              static_cast<Vec3 *>(ecs_get(w, entities[1], p))->x == rounds + warmup &&
              static_cast<Vec3 *>(ecs_get(w, entities[0], s))->x == rounds + warmup + 1,
          "benchmark checksum");
    rusage usage{};
    check(getrusage(RUSAGE_SELF, &usage) == 0, "benchmark RSS");
    printf("ECS %u table rows: p50 %.3f ms, p95 %.3f ms; %u mixed sparse rows: p50 %.3f ms, p95 %.3f ms; "
           "%u contiguous sparse rows: p50 %.3f ms, p95 %.3f ms; allocated %zu bytes, peak RSS %ld KiB\n",
           count, percentile(table_ns, rounds, 50) / 1e6, percentile(table_ns, rounds, 95) / 1e6,
           sparse_count, percentile(sparse_ns, rounds, 50) / 1e6, percentile(sparse_ns, rounds, 95) / 1e6,
           sparse_count, percentile(pool_ns, rounds, 50) / 1e6, percentile(pool_ns, rounds, 95) / 1e6,
           allocated, usage.ru_maxrss);
    free(entities);
    ecs_destroy(w);
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        benchmark();
        return 0;
    }
    check(argc == 1, "unexpected argument");
    lifecycle();
    limits();
    stress();
    puts("Veingine ECS tests passed");
}
