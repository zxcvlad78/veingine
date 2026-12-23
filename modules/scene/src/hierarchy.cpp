#include "veingine/scene/hierarchy.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::scene {
constexpr uint32_t none = UINT32_MAX;
struct NodeRecord {
    ecs::EcsEntity entity, parent;
    GlobalTransform *out;
    uint32_t parent_index;
    uint8_t mark;
};
struct BatchRecord {
    GlobalTransform *out;
    const ecs::EcsEntity *entities;
    const Parent *parents;
    uint32_t count;
};
// Every nonempty query batch occupies at least one node. Initially stage one
// publication range per batch; only a parented scene needs per-node metadata.
// Expand ranges backward in the same reservation after all validation.
union Record {
    NodeRecord node;
    BatchRecord batch;
};
struct Hierarchy {
    uint32_t max, hash_capacity, nodes;
    size_t bytes;
    Record *records;
    Matrix4 *matrices;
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
    if (!account(bytes, max, sizeof(Record) + sizeof(Matrix4) + sizeof(uint32_t)) ||
        !account(bytes, cap, sizeof(uint32_t)))
        return nullptr;
    auto *h = static_cast<Hierarchy *>(calloc(1, sizeof(Hierarchy)));
    if (!h)
        return nullptr;
    h->max = max;
    h->hash_capacity = cap;
    h->bytes = bytes;
    h->records = static_cast<Record *>(malloc(size_t(max) * sizeof(Record)));
    h->matrices = static_cast<Matrix4 *>(malloc(size_t(max) * sizeof(Matrix4)));
    h->stack = static_cast<uint32_t *>(malloc(size_t(max) * sizeof(uint32_t)));
    h->hash = static_cast<uint32_t *>(malloc(size_t(cap) * sizeof(uint32_t)));
    if (!h->records || !h->matrices || !h->stack || !h->hash) {
        hierarchy_destroy(h);
        return nullptr;
    }
    return h;
}
void hierarchy_destroy(Hierarchy *h) {
    if (!h)
        return;
    free(h->records);
    free(h->matrices);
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
        const auto other = h->records[h->hash[i] - 1].node.entity;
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
    uint32_t n = 0, ranges = 0;
    bool parented = false;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t ls{}, gs{}, ps{};
        auto *local = static_cast<const Transform *>(ecs::ecs_batch_column_const(&batch, ids.local, &ls));
        auto *global = static_cast<GlobalTransform *>(ecs::ecs_batch_column(&batch, ids.global, &gs));
        auto *parent = static_cast<const Parent *>(ecs::ecs_batch_column_const(&batch, ids.parent, &ps));
        if (!local || !global || !parent || ls != sizeof(Transform) || gs != sizeof(GlobalTransform) ||
            ps != sizeof(Parent))
            return HIERARCHY_INVALID;
        if (batch.count > h->max - n)
            return HIERARCHY_LIMIT;
        if (batch.count)
            h->records[ranges++].batch = {global, batch.entities, parent, batch.count};
        for (uint32_t i = 0; i < batch.count; ++i) {
            parented |= parent[i].entity.generation != 0;
            if (!transform_matrix(local[i], &h->matrices[n++]))
                return HIERARCHY_INVALID;
        }
    }
    if (status != ecs::ECS_END)
        return HIERARCHY_INVALID;
    if (parented) {
        uint32_t end = n;
        for (uint32_t i = ranges; i; --i) {
            const auto range = h->records[i - 1].batch;
            end -= range.count;
            for (uint32_t j = 0; j < range.count; ++j)
                h->records[end + j].node = {range.entities[j], range.parents[j].entity, range.out + j, none,
                                            0};
        }
        memset(h->hash, 0, size_t(h->hash_capacity) * sizeof(uint32_t));
        for (uint32_t i = 0; i < n; ++i)
            h->hash[slot(h, h->records[i].node.entity)] = i + 1;
        for (uint32_t i = 0; i < n; ++i) {
            auto &r = h->records[i].node;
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
            while (current != none && h->records[current].node.mark != 2) {
                auto &r = h->records[current].node;
                if (r.mark == 1)
                    return HIERARCHY_CYCLE;
                r.mark = 1;
                h->stack[depth++] = current;
                current = r.parent_index;
            }
            while (depth) {
                const uint32_t index = h->stack[--depth];
                auto &r = h->records[index].node;
                if (r.parent_index != none &&
                    !matrix_compose(h->matrices[r.parent_index], h->matrices[index], &h->matrices[index]))
                    return HIERARCHY_INVALID;
                r.mark = 2;
            }
        }
        for (uint32_t i = 0; i < n; ++i)
            h->records[i].node.out->matrix = h->matrices[i];
    } else {
        static_assert(sizeof(GlobalTransform) == sizeof(Matrix4) && offsetof(GlobalTransform, matrix) == 0);
        size_t offset = 0;
        for (uint32_t i = 0; i < ranges; ++i) {
            const auto &range = h->records[i].batch;
            memcpy(range.out, h->matrices + offset, size_t(range.count) * sizeof(Matrix4));
            offset += range.count;
        }
    }
    h->nodes = n;
    return HIERARCHY_OK;
}
} // namespace veingine::scene
