#include "veingine/scene/hierarchy.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::scene {
constexpr uint32_t none = UINT32_MAX;
struct Record {
    ecs::EcsEntity entity, parent;
    GlobalTransform *out;
    Matrix4 matrix;
    uint32_t parent_index;
    uint8_t mark;
};
struct Hierarchy {
    uint32_t max, hash_capacity, nodes;
    size_t bytes;
    Record *records;
    uint32_t *hash, *stack;
};
static bool account(size_t &n, size_t count, size_t item) {
    if (count > (SIZE_MAX - n) / item)
        return false;
    n += count * item;
    return true;
}
Hierarchy *hierarchy_create(uint32_t max) {
    if (!max || max > UINT32_MAX / 2)
        return nullptr;
    uint32_t cap = 1;
    while (cap < max * 2) {
        if (cap > UINT32_MAX / 2)
            return nullptr;
        cap *= 2;
    }
    size_t bytes = sizeof(Hierarchy);
    if (!account(bytes, max, sizeof(Record) + sizeof(uint32_t)) || !account(bytes, cap, sizeof(uint32_t)))
        return nullptr;
    auto *h = static_cast<Hierarchy *>(calloc(1, sizeof(Hierarchy)));
    if (!h)
        return nullptr;
    h->max = max;
    h->hash_capacity = cap;
    h->bytes = bytes;
    h->records = static_cast<Record *>(malloc(size_t(max) * sizeof(Record)));
    h->stack = static_cast<uint32_t *>(malloc(size_t(max) * sizeof(uint32_t)));
    h->hash = static_cast<uint32_t *>(malloc(size_t(cap) * sizeof(uint32_t)));
    if (!h->records || !h->stack || !h->hash) {
        hierarchy_destroy(h);
        return nullptr;
    }
    return h;
}
void hierarchy_destroy(Hierarchy *h) {
    if (!h)
        return;
    free(h->records);
    free(h->stack);
    free(h->hash);
    free(h);
}
HierarchyStats hierarchy_stats(const Hierarchy *h) {
    return h ? HierarchyStats{h->nodes, h->bytes} : HierarchyStats{};
}
static uint32_t slot(const Hierarchy *h, ecs::EcsEntity e) {
    uint64_t x = (uint64_t(e.generation) << 32) | e.index;
    x ^= x >> 30;
    x *= UINT64_C(0xbf58476d1ce4e5b9);
    x ^= x >> 27;
    x *= UINT64_C(0x94d049bb133111eb);
    x ^= x >> 31;
    const uint32_t mask = h->hash_capacity - 1;
    uint32_t i = uint32_t(x) & mask;
    while (h->hash[i]) {
        const auto other = h->records[h->hash[i] - 1].entity;
        if (e.index == other.index && e.generation == other.generation)
            break;
        i = (i + 1) & mask;
    }
    return i;
}
HierarchyStatus hierarchy_update(Hierarchy *h, ecs::EcsWorld *world, const SceneComponents &ids) {
    if (!h || !scene_components_valid(world, ids))
        return HIERARCHY_INVALID;
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(world, {&ids.local, 1}, {}, &q) != ecs::ECS_OK)
        return HIERARCHY_INVALID;
    uint32_t n = 0;
    bool parented = false;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t ls{}, gs{}, ps{};
        auto *local = static_cast<const Transform *>(ecs::ecs_batch_column(&batch, ids.local, &ls));
        auto *global = static_cast<GlobalTransform *>(ecs::ecs_batch_column(&batch, ids.global, &gs));
        auto *parent = static_cast<const Parent *>(ecs::ecs_batch_column(&batch, ids.parent, &ps));
        if (!local || !global || !parent || ls != sizeof(Transform) || gs != sizeof(GlobalTransform) ||
            ps != sizeof(Parent))
            return HIERARCHY_INVALID;
        if (batch.count > h->max - n)
            return HIERARCHY_LIMIT;
        for (uint32_t i = 0; i < batch.count; ++i) {
            auto &r = h->records[n++];
            r = {batch.entities[i], parent[i].entity, &global[i], {}, none, 0};
            parented |= r.parent.generation != 0;
            if (!transform_matrix(local[i], &r.matrix))
                return HIERARCHY_INVALID;
        }
    }
    if (status != ecs::ECS_END)
        return HIERARCHY_INVALID;
    if (parented) {
        memset(h->hash, 0, size_t(h->hash_capacity) * sizeof(uint32_t));
        for (uint32_t i = 0; i < n; ++i)
            h->hash[slot(h, h->records[i].entity)] = i + 1;
        for (uint32_t i = 0; i < n; ++i) {
            auto &r = h->records[i];
            if (r.parent.generation) {
                uint32_t found = h->hash[slot(h, r.parent)];
                if (!found)
                    return HIERARCHY_INVALID;
                r.parent_index = found - 1;
            }
        }
        // Walk unresolved ancestry, then unwind parent-before-child.
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t current = i, depth = 0;
            while (current != none && h->records[current].mark != 2) {
                auto &r = h->records[current];
                if (r.mark == 1)
                    return HIERARCHY_CYCLE;
                r.mark = 1;
                h->stack[depth++] = current;
                current = r.parent_index;
            }
            while (depth) {
                auto &r = h->records[h->stack[--depth]];
                if (r.parent_index != none &&
                    !matrix_compose(h->records[r.parent_index].matrix, r.matrix, &r.matrix))
                    return HIERARCHY_INVALID;
                r.mark = 2;
            }
        }
    }
    for (uint32_t i = 0; i < n; ++i)
        h->records[i].out->matrix = h->records[i].matrix;
    h->nodes = n;
    return HIERARCHY_OK;
}
} // namespace veingine::scene
