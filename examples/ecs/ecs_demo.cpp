#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

using namespace veingine::ecs;

struct Position {
    float x, y, z;
};
struct Velocity {
    float x, y, z;
};
struct Mass {
    float kilograms;
};
struct SparseMark {
    uint32_t visits;
};

static uint64_t ns() {
    timespec t{};
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0)
        return 0;
    return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}

static uint32_t number(const char *text, uint32_t max) {
    char *end = nullptr;
    const unsigned long n = strtoul(text, &end, 10);
    return end != text && !*end && n && n <= max ? static_cast<uint32_t>(n) : 0;
}

static int compare(const void *a, const void *b) {
    const auto x = *static_cast<const uint64_t *>(a);
    const auto y = *static_cast<const uint64_t *>(b);
    return (x > y) - (x < y);
}

static bool initialize(EcsWorld *world, EcsComponent position, EcsComponent velocity, uint32_t count) {
    EcsQuery query{};
    const EcsComponent ids[]{position, velocity};
    if (ecs_query_begin(world, {ids, 2}, {}, &query) != ECS_OK)
        return false;
    EcsBatch batch{};
    EcsStatus status;
    uint32_t seen = 0;
    while ((status = ecs_query_next(&query, &batch)) == ECS_OK) {
        size_t stride = 0;
        auto *v = static_cast<Velocity *>(ecs_batch_column(&batch, velocity, &stride));
        if (!v || stride != sizeof(Velocity))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            v[i] = {1, 2, 3};
        seen += batch.count;
    }
    return status == ECS_END && seen == count;
}

static bool step(EcsWorld *world, EcsComponent position, EcsComponent velocity, uint32_t count) {
    EcsQuery query{};
    const EcsComponent ids[]{position, velocity};
    if (ecs_query_begin(world, {ids, 2}, {}, &query) != ECS_OK)
        return false;
    EcsStatus status;
    EcsBatch batch{};
    uint32_t seen = 0;
    while ((status = ecs_query_next(&query, &batch)) == ECS_OK) {
        size_t ps = 0, vs = 0;
        auto *p = static_cast<Position *>(ecs_batch_column(&batch, position, &ps));
        const auto *v = static_cast<const Velocity *>(ecs_batch_column(&batch, velocity, &vs));
        if (!p || !v || ps != sizeof(Position) || vs != sizeof(Velocity))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i) {
            p[i].x += v[i].x;
            p[i].y += v[i].y;
            p[i].z += v[i].z;
        }
        seen += batch.count;
    }
    return status == ECS_END && seen == count;
}

static bool sparse_scan(EcsWorld *world, EcsComponent position, EcsComponent marker, uint32_t count,
                        uint32_t tick) {
    EcsQuery query{};
    const EcsComponent ids[]{position, marker};
    if (ecs_query_begin(world, {ids, 2}, {}, &query) != ECS_OK)
        return false;
    EcsBatch batch{};
    EcsStatus status;
    uint32_t seen = 0;
    while ((status = ecs_query_next(&query, &batch)) == ECS_OK) {
        size_t stride = 0;
        const auto *p = static_cast<const Position *>(ecs_batch_column(&batch, position, &stride));
        if (!p || stride != sizeof(Position))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            if (p[i].x != static_cast<float>(tick) || !ecs_has(world, batch.entities[i], marker))
                return false;
        seen += batch.count;
    }
    return status == ECS_END && seen == count;
}

// A sparse-only query can stream the dense pool without archetype row lookups.
static bool sparse_update(EcsWorld *world, EcsComponent marker, uint32_t count) {
    EcsQuery query{};
    if (ecs_query_begin(world, {&marker, 1}, {}, &query) != ECS_OK)
        return false;
    EcsBatch batch{};
    EcsStatus status;
    uint32_t seen = 0;
    while ((status = ecs_query_next(&query, &batch)) == ECS_OK) {
        size_t stride = 0;
        auto *values = static_cast<SparseMark *>(ecs_batch_column(&batch, marker, &stride));
        if (!values || stride != sizeof(SparseMark) || batch.count != count)
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            ++values[i].visits;
        seen += batch.count;
    }
    return status == ECS_END && seen == count;
}

int main(int argc, char **argv) {
    uint32_t count = 100000, frames = 120;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--entities") && i + 1 < argc)
            count = number(argv[++i], 1000000);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = number(argv[++i], 10000);
        else
            return 2;
    }
    if (!count || !frames)
        return 2;
    EcsWorld *world = ecs_create({count, 4, 4});
    auto *entities = static_cast<EcsEntity *>(malloc(size_t(count) * sizeof(EcsEntity)));
    auto *dense_ns = static_cast<uint64_t *>(malloc(size_t(frames) * sizeof(uint64_t)));
    auto *sparse_ns = static_cast<uint64_t *>(malloc(size_t(frames) * sizeof(uint64_t)));
    auto *direct_ns = static_cast<uint64_t *>(malloc(size_t(frames) * sizeof(uint64_t)));
    bool ok = false;
    uint32_t sparse_count = 0, migrated = 0;
    constexpr uint32_t warmup = 20;
    do {
        if (!world || !entities || !dense_ns || !sparse_ns || !direct_ns)
            break;
        EcsComponent position{}, velocity{}, mass{}, marker{};
        if (ecs_register(world, {sizeof(Position), alignof(Position), ECS_ARCHETYPE}, &position) != ECS_OK ||
            ecs_register(world, {sizeof(Velocity), alignof(Velocity), ECS_ARCHETYPE}, &velocity) != ECS_OK ||
            ecs_register(world, {sizeof(Mass), alignof(Mass), ECS_ARCHETYPE}, &mass) != ECS_OK ||
            ecs_register(world, {sizeof(SparseMark), alignof(SparseMark), ECS_SPARSE}, &marker) != ECS_OK)
            break;
        const EcsComponent ids[]{position, velocity, mass};
        const EcsTypes moving{ids, 2};
        if (ecs_reserve(world, moving, count) != ECS_OK ||
            ecs_reserve(world, EcsTypes{ids, 3}, (count + 3) / 4) != ECS_OK ||
            ecs_reserve_sparse(world, marker, (count + 15) / 16) != ECS_OK ||
            ecs_spawn_many(world, moving, count, entities) != ECS_OK)
            break;
        bool structural_ok = true;
        const Mass sample{1};
        const SparseMark mark{0};
        for (uint32_t i = 0; i < count; ++i) {
            if (i % 4 == 0) {
                if (ecs_add(world, entities[i], mass, &sample) != ECS_OK) {
                    structural_ok = false;
                    break;
                }
                ++migrated;
            }
            if (i % 16 == 0) {
                if (ecs_add(world, entities[i], marker, &mark) != ECS_OK) {
                    structural_ok = false;
                    break;
                }
                ++sparse_count;
            }
        }
        if (!structural_ok || !initialize(world, position, velocity, count))
            break;
        const EcsStats before = ecs_stats(world);
        bool ran = true;
        for (uint32_t tick = 1; tick <= frames + warmup; ++tick) {
            auto start = ns();
            if (!step(world, position, velocity, count)) {
                ran = false;
                break;
            }
            auto elapsed = ns() - start;
            start = ns();
            if (!sparse_scan(world, position, marker, sparse_count, tick)) {
                ran = false;
                break;
            }
            const auto sparse_elapsed = ns() - start;
            start = ns();
            if (!sparse_update(world, marker, sparse_count)) {
                ran = false;
                break;
            }
            const auto direct_elapsed = ns() - start;
            if (tick > warmup) {
                dense_ns[tick - warmup - 1] = elapsed;
                sparse_ns[tick - warmup - 1] = sparse_elapsed;
                direct_ns[tick - warmup - 1] = direct_elapsed;
            }
        }
        if (!ran)
            break;
        const EcsStats after = ecs_stats(world);
        if (after.entities != count || before.allocated_bytes != after.allocated_bytes)
            break;
        // Check the final component data and sparse-membership exclusion on every entity.
        const float total = static_cast<float>(warmup + frames);
        bool valid = true;
        for (uint32_t i = 0; i < count; ++i) {
            const auto *p = static_cast<const Position *>(ecs_get_const(world, entities[i], position));
            if (!p || p->x != total || p->y != total * 2 || p->z != total * 3 ||
                ecs_has(world, entities[i], mass) != (i % 4 == 0) ||
                ecs_has(world, entities[i], marker) != (i % 16 == 0)) {
                valid = false;
                break;
            }
            const auto *mark = static_cast<const SparseMark *>(ecs_get_const(world, entities[i], marker));
            if ((i % 16 == 0 && (!mark || mark->visits != warmup + frames)) || (i % 16 != 0 && mark)) {
                valid = false;
                break;
            }
        }
        if (!valid)
            break;
        qsort(dense_ns, frames, sizeof(uint64_t), compare);
        qsort(sparse_ns, frames, sizeof(uint64_t), compare);
        qsort(direct_ns, frames, sizeof(uint64_t), compare);
        const uint32_t p95 = (frames * 95 + 99) / 100 - 1;
        printf("ECS %u entities, %u archetypes, %u migrations, %u sparse markers; storage %zu B (%zu "
               "B/entity, tracked not RSS)\n",
               count, after.archetypes, migrated, sparse_count, after.allocated_bytes,
               after.allocated_bytes / count);
        printf("Dense SoA update p50/p95 %.3f/%.3f ms; sparse filtered scan p50/p95 %.3f/%.3f ms; %u frames "
               "after %u warmup, no allocation growth\n",
               dense_ns[frames / 2] / 1000000.0, dense_ns[p95] / 1000000.0, sparse_ns[frames / 2] / 1000000.0,
               sparse_ns[p95] / 1000000.0, frames, warmup);
        printf("Direct sparse pool update p50/p95 %.3f/%.3f ms (%u values, contiguous)\n",
               direct_ns[frames / 2] / 1000000.0, direct_ns[p95] / 1000000.0, sparse_count);
        ok = true;
    } while (false);
    free(entities);
    free(dense_ns);
    free(sparse_ns);
    free(direct_ns);
    ecs_destroy(world);
    if (!ok)
        fprintf(stderr, "ECS example failed\n");
    return ok ? 0 : 1;
}
