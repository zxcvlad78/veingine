#include "detail.hpp"

namespace veingine::ecs {

uint64_t hash_types(EcsTypes types) {
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    for (uint32_t i = 0; i < types.count; ++i) {
        h ^= types.ids[i];
        h *= UINT64_C(0x100000001b3);
    }
    // Finalize before masking the open-address hash table index.
    h ^= h >> 30;
    h *= UINT64_C(0xbf58476d1ce4e5b9);
    h ^= h >> 27;
    h *= UINT64_C(0x94d049bb133111eb);
    return h ^ (h >> 31);
}
size_t hash_slot(const EcsWorld *w, EcsTypes types, uint64_t hash) {
    size_t i = static_cast<size_t>(hash) & (w->hash_capacity - 1);
    while (w->table_hash[i]) {
        const auto &t = w->tables[w->table_hash[i] - 1];
        if (t.hash == hash && t.count == types.count &&
            (!t.count || !memcmp(t.ids, types.ids, size_t(t.count) * sizeof(EcsComponent))))
            break;
        i = (i + 1) & (w->hash_capacity - 1);
    }
    return i;
}
void release_table(Table &t) {
    free(t.dense.entities);
    if (t.columns)
        for (uint32_t i = 0; i < t.count; ++i)
            memory::free_aligned(t.columns[i]);
    free(t.columns);
    free(t.ids);
}
static EcsStatus resize_table(EcsWorld *w, Table &t, uint32_t capacity) {
    if (capacity <= t.dense.capacity)
        return ECS_OK;
    auto *entities = static_cast<EcsEntity *>(array_allocate(capacity, sizeof(EcsEntity), false));
    if (!entities)
        return ECS_MEMORY;
    auto **columns = t.count ? static_cast<void **>(array_allocate(t.count, sizeof(void *), true)) : nullptr;
    if (t.count && !columns) {
        free(entities);
        return ECS_MEMORY;
    }
    for (uint32_t i = 0; i < t.count; ++i) {
        const auto &component = w->components[t.ids[i]];
        if (!component.stride)
            continue;
        columns[i] = column_allocate(capacity, component);
        if (!columns[i]) {
            for (uint32_t j = 0; j < i; ++j)
                memory::free_aligned(columns[j]);
            free(columns);
            free(entities);
            return ECS_MEMORY;
        }
        if (t.dense.count)
            memcpy(columns[i], t.columns[i], component.stride * t.dense.count);
    }
    if (t.dense.count)
        memcpy(entities, t.dense.entities, sizeof(EcsEntity) * t.dense.count);
    free(t.dense.entities);
    t.dense.entities = entities;
    if (t.columns)
        for (uint32_t i = 0; i < t.count; ++i)
            memory::free_aligned(t.columns[i]);
    free(t.columns);
    t.columns = columns;
    t.dense.capacity = capacity;
    return ECS_OK;
}

EcsStatus ensure_table(EcsWorld *w, EcsTypes types, uint32_t additional, uint32_t reserve,
                              uint32_t *out, bool *changed) {
    uint64_t hash = hash_types(types);
    size_t slot = hash_slot(w, types, hash);
    if (!w->table_hash[slot]) {
        if (w->table_count == w->config.max_archetypes)
            return ECS_LIMIT;
        Table fresh{};
        fresh.hash = hash;
        fresh.count = types.count;
        if (types.count) {
            fresh.ids = static_cast<EcsComponent *>(array_allocate(types.count, sizeof(EcsComponent), false));
            if (!fresh.ids)
                return ECS_MEMORY;
            memcpy(fresh.ids, types.ids, size_t(types.count) * sizeof(EcsComponent));
        }
        uint32_t capacity = reserve > additional ? reserve : additional;
        EcsStatus status = resize_table(w, fresh, capacity);
        if (status != ECS_OK) {
            free(fresh.ids);
            return status;
        }
        uint32_t index = w->table_count++;
        w->tables[index] = fresh;
        w->table_hash[slot] = index + 1;
        *out = index;
        *changed = true;
        return ECS_OK;
    }
    uint32_t index = w->table_hash[slot] - 1;
    auto &t = w->tables[index];
    if (additional > w->config.max_entities - t.dense.count)
        return ECS_LIMIT;
    uint32_t needed = t.dense.count + additional;
    uint32_t capacity = t.dense.capacity;
    if (needed > capacity)
        capacity = grow(capacity, needed, w->config.max_entities);
    if (reserve > capacity)
        capacity = reserve;
    if (capacity > t.dense.capacity) {
        EcsStatus status = resize_table(w, t, capacity);
        if (status != ECS_OK)
            return status;
        *changed = true;
    }
    *out = index;
    return ECS_OK;
}

void erase_table_row(EcsWorld *w, Table &table, uint32_t row) {
    uint32_t last = --table.dense.count;
    if (row == last)
        return;
    EcsEntity moved = table.dense.entities[last];
    table.dense.entities[row] = moved;
    w->locations[moved.index].row = row;
    for (uint32_t i = 0; i < table.count; ++i)
        copy_row(table.columns[i], row, table.columns[i], last, w->components[table.ids[i]].stride);
}
// The destination is preflighted and differs from the source. Stream the two
// sorted signatures once for both ordinary edits and required bundles.
void move_table_row(EcsWorld *w, EcsEntity e, uint32_t dest_index, const void *initial,
                           bool requirements) {
    auto &l = w->locations[e.index];
    auto &source = w->tables[l.table];
    auto &dest = w->tables[dest_index];
    const uint32_t row = dest.dense.count++;
    dest.dense.entities[row] = e;
    for (uint32_t i = 0, j = 0; i < dest.count; ++i) {
        const auto id = dest.ids[i];
        auto &c = w->components[id];
        while (j < source.count && source.ids[j] < id)
            ++j;
        if (j < source.count && source.ids[j] == id)
            copy_row(dest.columns[i], row, source.columns[j++], l.row, c.stride);
        else {
            initialize_row(dest.columns[i], c, row, requirements ? required_value(w, id) : initial);
            c.used = true;
        }
    }
    erase_table_row(w, source, l.row);
    l.table = dest_index;
    l.row = row;
}

} // namespace veingine::ecs
