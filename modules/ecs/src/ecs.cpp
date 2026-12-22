#include "veingine/ecs.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine {

static constexpr uint32_t none = UINT32_MAX;
static constexpr uint32_t component_bits = sizeof(EcsMask) * 8;

struct Location {
    uint32_t generation, table, row, next;
};
struct Dense {
    EcsEntity *entities;
    uint32_t count, capacity;
};
struct Table {
    Dense dense;
    EcsMask mask;
    void *columns[component_bits];
};
struct Pool {
    Dense dense;
    uint32_t *indices; // Dense row + 1; zero means absent.
    void *values;
};
struct Component {
    EcsComponentDesc desc;
    size_t stride;
    Pool sparse;
};
struct EcsWorld {
    EcsConfig config;
    uint64_t version;
    uint32_t live, free_count, free_head, component_count, table_count;
    EcsMask registered, sparse_mask;
    Location *locations;
    Table *tables;
    uint32_t *table_hash; // Table ID + 1; zero means absent.
    size_t hash_capacity;
    Component components[component_bits];
};

static bool multiply(size_t a, size_t b, size_t *out) {
    if (b && a > SIZE_MAX / b)
        return false;
    *out = a * b;
    return true;
}
static void *array_allocate(size_t count, size_t size, bool zero) {
    size_t bytes{};
    if (!multiply(count, size, &bytes) || !bytes)
        return nullptr;
    return zero ? calloc(count, size) : malloc(bytes);
}
static void *column_allocate(uint32_t capacity, const Component &component) {
    if (!component.stride)
        return nullptr;
    size_t bytes{};
    if (!multiply(capacity, component.stride, &bytes) || !bytes)
        return nullptr;
    size_t alignment = component.desc.alignment;
    if (alignment < sizeof(void *))
        alignment = sizeof(void *);
    void *result{};
    return posix_memalign(&result, alignment, bytes) == 0 ? result : nullptr;
}
static void *at(void *data, size_t stride, uint32_t row) {
    return stride ? static_cast<unsigned char *>(data) + stride * row : nullptr;
}
static const void *at_const(const void *data, size_t stride, uint32_t row) {
    return stride ? static_cast<const unsigned char *>(data) + stride * row : nullptr;
}
static void copy_row(void *dst, uint32_t d, const void *src, uint32_t s, size_t stride) {
    if (stride)
        memcpy(at(dst, stride, d), at_const(src, stride, s), stride);
}
static void initialize_row(void *data, const Component &c, uint32_t row, const void *value) {
    if (!c.stride)
        return;
    void *target = at(data, c.stride, row);
    memset(target, 0, c.stride);
    if (value)
        memcpy(target, value, c.desc.size);
}
static uint32_t first_bit(EcsMask mask) { return static_cast<uint32_t>(__builtin_ctzll(mask)); }
EcsMask ecs_bit(EcsComponent component) { return component < component_bits ? EcsMask{1} << component : 0; }

static size_t hash_mask(EcsMask mask, size_t capacity) {
    // SplitMix64 finalizer distributes dense bitset signatures.
    mask ^= mask >> 30;
    mask *= UINT64_C(0xbf58476d1ce4e5b9);
    mask ^= mask >> 27;
    mask *= UINT64_C(0x94d049bb133111eb);
    mask ^= mask >> 31;
    return static_cast<size_t>(mask) & (capacity - 1);
}
static size_t hash_slot(const EcsWorld *w, EcsMask mask) {
    size_t i = hash_mask(mask, w->hash_capacity);
    while (w->table_hash[i] && w->tables[w->table_hash[i] - 1].mask != mask)
        i = (i + 1) & (w->hash_capacity - 1);
    return i;
}
static uint32_t grow(uint32_t current, uint32_t need, uint32_t limit) {
    uint32_t capacity = current ? current : 1;
    while (capacity < need)
        capacity = capacity > limit / 2 ? limit : capacity * 2;
    return capacity;
}
static bool valid_mask(const EcsWorld *w, EcsMask mask) { return !(mask & ~w->registered); }
static bool table_mask(const EcsWorld *w, EcsMask mask) {
    return valid_mask(w, mask) && !(mask & w->sparse_mask);
}
static bool mutable_world(const EcsWorld *w) { return w->version != UINT64_MAX; }

EcsWorld *ecs_create(EcsConfig config) {
    if (!config.max_entities || !config.max_components || config.max_components > component_bits ||
        !config.max_archetypes)
        return nullptr;
    size_t desired{};
    if (!multiply(config.max_archetypes, 2, &desired))
        return nullptr;
    size_t hash_capacity = 1;
    while (hash_capacity < desired) {
        if (hash_capacity > SIZE_MAX / 2)
            return nullptr;
        hash_capacity *= 2;
    }
    auto *w = static_cast<EcsWorld *>(calloc(1, sizeof(EcsWorld)));
    if (!w)
        return nullptr;
    w->config = config;
    w->locations = static_cast<Location *>(array_allocate(config.max_entities, sizeof(Location), false));
    w->tables = static_cast<Table *>(array_allocate(config.max_archetypes, sizeof(Table), true));
    w->table_hash = static_cast<uint32_t *>(array_allocate(hash_capacity, sizeof(uint32_t), true));
    if (!w->locations || !w->tables || !w->table_hash) {
        ecs_destroy(w);
        return nullptr;
    }
    w->hash_capacity = hash_capacity;
    w->version = 1;
    w->free_count = config.max_entities;
    w->free_head = 0;
    for (uint32_t i = 0; i < config.max_entities; ++i)
        w->locations[i] = {1, none, 0, i == config.max_entities - 1 ? none : i + 1};
    w->table_count = 1;
    w->table_hash[hash_slot(w, 0)] = 1;
    return w;
}

static void release_table(Table &t) {
    free(t.dense.entities);
    for (EcsMask mask = t.mask; mask; mask &= mask - 1)
        free(t.columns[first_bit(mask)]);
}
void ecs_destroy(EcsWorld *w) {
    if (!w)
        return;
    for (uint32_t i = 0; i < w->table_count; ++i)
        release_table(w->tables[i]);
    for (uint32_t i = 0; i < w->component_count; ++i) {
        auto &pool = w->components[i].sparse;
        free(pool.indices);
        free(pool.values);
        free(pool.dense.entities);
    }
    free(w->table_hash);
    free(w->tables);
    free(w->locations);
    free(w);
}

EcsStatus ecs_register(EcsWorld *w, EcsComponentDesc desc, EcsComponent *out) {
    if (!w || !out || !desc.alignment || (desc.alignment & (desc.alignment - 1)) ||
        (!desc.size && desc.alignment != 1) ||
        (desc.storage != ECS_ARCHETYPE && desc.storage != ECS_SPARSE) ||
        desc.size > SIZE_MAX - (desc.alignment - 1))
        return ECS_INVALID;
    if (!mutable_world(w) || w->component_count == w->config.max_components)
        return ECS_LIMIT;
    Component c{};
    c.desc = desc;
    c.stride = (desc.size + desc.alignment - 1) & ~(desc.alignment - 1);
    if (desc.storage == ECS_SPARSE) {
        c.sparse.indices =
            static_cast<uint32_t *>(array_allocate(w->config.max_entities, sizeof(uint32_t), true));
        if (!c.sparse.indices)
            return ECS_MEMORY;
    }
    uint32_t id = w->component_count++;
    w->components[id] = c;
    w->registered |= ecs_bit(id);
    if (desc.storage == ECS_SPARSE)
        w->sparse_mask |= ecs_bit(id);
    *out = id;
    ++w->version;
    return ECS_OK;
}

static EcsStatus resize_table(EcsWorld *w, Table &t, uint32_t capacity) {
    if (capacity <= t.dense.capacity)
        return ECS_OK;
    auto *entities = static_cast<EcsEntity *>(array_allocate(capacity, sizeof(EcsEntity), false));
    if (!entities)
        return ECS_MEMORY;
    void *columns[component_bits]{};
    for (EcsMask mask = t.mask; mask; mask &= mask - 1) {
        uint32_t c = first_bit(mask);
        const auto &component = w->components[c];
        if (!component.stride)
            continue;
        columns[c] = column_allocate(capacity, component);
        if (!columns[c]) {
            for (void *column : columns)
                free(column);
            free(entities);
            return ECS_MEMORY;
        }
        if (t.dense.count)
            memcpy(columns[c], t.columns[c], component.stride * t.dense.count);
    }
    if (t.dense.count)
        memcpy(entities, t.dense.entities, sizeof(EcsEntity) * t.dense.count);
    free(t.dense.entities);
    t.dense.entities = entities;
    for (EcsMask mask = t.mask; mask; mask &= mask - 1) {
        uint32_t c = first_bit(mask);
        free(t.columns[c]);
        t.columns[c] = columns[c];
    }
    t.dense.capacity = capacity;
    return ECS_OK;
}

static EcsStatus ensure_table(EcsWorld *w, EcsMask mask, uint32_t additional, uint32_t reserve, uint32_t *out,
                              bool *changed) {
    size_t slot = hash_slot(w, mask);
    if (!w->table_hash[slot]) {
        if (w->table_count == w->config.max_archetypes)
            return ECS_LIMIT;
        Table fresh{};
        fresh.mask = mask;
        uint32_t capacity = reserve > additional ? reserve : additional;
        EcsStatus status = resize_table(w, fresh, capacity);
        if (status != ECS_OK)
            return status;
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

static EcsStatus resize_pool(Component &c, uint32_t capacity) {
    auto &p = c.sparse;
    if (capacity <= p.dense.capacity)
        return ECS_OK;
    auto *entities = static_cast<EcsEntity *>(array_allocate(capacity, sizeof(EcsEntity), false));
    if (!entities)
        return ECS_MEMORY;
    void *values = column_allocate(capacity, c);
    if (c.stride && !values) {
        free(entities);
        return ECS_MEMORY;
    }
    if (p.dense.count) {
        memcpy(entities, p.dense.entities, sizeof(EcsEntity) * p.dense.count);
        if (c.stride)
            memcpy(values, p.values, c.stride * p.dense.count);
    }
    free(p.dense.entities);
    free(p.values);
    p.dense.entities = entities;
    p.values = values;
    p.dense.capacity = capacity;
    return ECS_OK;
}

EcsStatus ecs_reserve(EcsWorld *w, EcsMask mask, uint32_t capacity) {
    if (!w || !table_mask(w, mask))
        return ECS_INVALID;
    if (!mutable_world(w) || capacity > w->config.max_entities)
        return ECS_LIMIT;
    bool changed{};
    uint32_t index{};
    EcsStatus status = ensure_table(w, mask, 0, capacity, &index, &changed);
    if (status == ECS_OK && changed)
        ++w->version;
    return status;
}
EcsStatus ecs_reserve_sparse(EcsWorld *w, EcsComponent component, uint32_t capacity) {
    if (!w || component >= w->component_count || !(w->sparse_mask & ecs_bit(component)))
        return ECS_INVALID;
    if (!mutable_world(w) || capacity > w->config.max_entities)
        return ECS_LIMIT;
    auto &c = w->components[component];
    if (capacity <= c.sparse.dense.capacity)
        return ECS_OK;
    EcsStatus status = resize_pool(c, capacity);
    if (status == ECS_OK)
        ++w->version;
    return status;
}

bool ecs_alive(const EcsWorld *w, EcsEntity e) {
    if (!w || !e.generation || e.index >= w->config.max_entities)
        return false;
    const auto &l = w->locations[e.index];
    return l.generation == e.generation && l.table != none;
}
bool ecs_has(const EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!ecs_alive(w, e) || component >= w->component_count)
        return false;
    const auto &c = w->components[component];
    return c.desc.storage == ECS_SPARSE
               ? c.sparse.indices[e.index] != 0
               : (w->tables[w->locations[e.index].table].mask & ecs_bit(component)) != 0;
}
const void *ecs_get_const(const EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!ecs_has(w, e, component))
        return nullptr;
    const auto &c = w->components[component];
    if (c.desc.storage == ECS_SPARSE)
        return at_const(c.sparse.values, c.stride, c.sparse.indices[e.index] - 1);
    const auto &l = w->locations[e.index];
    return at_const(w->tables[l.table].columns[component], c.stride, l.row);
}
void *ecs_get(EcsWorld *w, EcsEntity e, EcsComponent component) {
    return const_cast<void *>(ecs_get_const(w, e, component));
}
EcsStatus ecs_set(EcsWorld *w, EcsEntity e, EcsComponent component, const void *value) {
    if (!ecs_alive(w, e) || component >= w->component_count)
        return ECS_INVALID;
    if (!ecs_has(w, e, component))
        return ECS_NOT_FOUND;
    size_t size = w->components[component].desc.size;
    if (size) {
        void *target = ecs_get(w, e, component);
        if (value)
            memmove(target, value, size);
        else
            memset(target, 0, size);
    }
    return ECS_OK;
}

EcsStatus ecs_spawn_many(EcsWorld *w, EcsMask mask, uint32_t count, EcsEntity *out) {
    if (!w || !table_mask(w, mask) || (count && !out))
        return ECS_INVALID;
    if (!count)
        return ECS_OK;
    if (!mutable_world(w) || count > w->free_count)
        return ECS_LIMIT;
    uint32_t index{};
    bool changed{};
    EcsStatus status = ensure_table(w, mask, count, 0, &index, &changed);
    if (status != ECS_OK)
        return status;
    auto &table = w->tables[index];
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t id = w->free_head;
        auto &l = w->locations[id];
        w->free_head = l.next;
        EcsEntity e{id, l.generation};
        uint32_t row = table.dense.count++;
        table.dense.entities[row] = e;
        l.table = index;
        l.row = row;
        for (EcsMask m = mask; m; m &= m - 1) {
            uint32_t c = first_bit(m);
            initialize_row(table.columns[c], w->components[c], row, nullptr);
        }
        out[i] = e;
    }
    w->live += count;
    w->free_count -= count;
    ++w->version;
    return ECS_OK;
}
EcsStatus ecs_spawn(EcsWorld *w, EcsMask mask, EcsEntity *out) { return ecs_spawn_many(w, mask, 1, out); }

static void erase_table_row(EcsWorld *w, Table &table, uint32_t row) {
    uint32_t last = --table.dense.count;
    if (row == last)
        return;
    EcsEntity moved = table.dense.entities[last];
    table.dense.entities[row] = moved;
    w->locations[moved.index].row = row;
    for (EcsMask m = table.mask; m; m &= m - 1) {
        uint32_t c = first_bit(m);
        copy_row(table.columns[c], row, table.columns[c], last, w->components[c].stride);
    }
}
static void erase_sparse(Component &component, uint32_t id) {
    auto &p = component.sparse;
    uint32_t row = p.indices[id] - 1;
    uint32_t last = --p.dense.count;
    p.indices[id] = 0;
    if (row == last)
        return;
    EcsEntity moved = p.dense.entities[last];
    p.dense.entities[row] = moved;
    p.indices[moved.index] = row + 1;
    copy_row(p.values, row, p.values, last, component.stride);
}
EcsStatus ecs_despawn(EcsWorld *w, EcsEntity e) {
    if (!ecs_alive(w, e))
        return ECS_INVALID;
    if (!mutable_world(w))
        return ECS_LIMIT;
    auto &l = w->locations[e.index];
    for (EcsMask m = w->sparse_mask; m; m &= m - 1) {
        auto &c = w->components[first_bit(m)];
        if (c.sparse.indices[e.index])
            erase_sparse(c, e.index);
    }
    erase_table_row(w, w->tables[l.table], l.row);
    l.table = none;
    if (l.generation != UINT32_MAX) {
        ++l.generation;
        l.next = w->free_head;
        w->free_head = e.index;
        ++w->free_count;
    }
    --w->live;
    ++w->version;
    return ECS_OK;
}

static EcsStatus migrate(EcsWorld *w, EcsEntity e, EcsMask new_mask, EcsComponent added,
                         const void *initial) {
    auto &l = w->locations[e.index];
    auto &source = w->tables[l.table];
    uint32_t dest_index{};
    bool changed{};
    EcsStatus status = ensure_table(w, new_mask, 1, 0, &dest_index, &changed);
    if (status != ECS_OK)
        return status;
    auto &dest = w->tables[dest_index];
    uint32_t row = dest.dense.count++;
    dest.dense.entities[row] = e;
    for (EcsMask m = new_mask; m; m &= m - 1) {
        uint32_t c = first_bit(m);
        if (c == added)
            initialize_row(dest.columns[c], w->components[c], row, initial);
        else
            copy_row(dest.columns[c], row, source.columns[c], l.row, w->components[c].stride);
    }
    erase_table_row(w, source, l.row);
    l.table = dest_index;
    l.row = row;
    ++w->version;
    return ECS_OK;
}

EcsStatus ecs_add(EcsWorld *w, EcsEntity e, EcsComponent component, const void *initial) {
    if (!ecs_alive(w, e) || component >= w->component_count)
        return ECS_INVALID;
    if (ecs_has(w, e, component))
        return ECS_EXISTS;
    if (!mutable_world(w))
        return ECS_LIMIT;
    auto &c = w->components[component];
    if (c.desc.storage == ECS_ARCHETYPE)
        return migrate(w, e, w->tables[w->locations[e.index].table].mask | ecs_bit(component), component,
                       initial);
    auto &p = c.sparse;
    if (p.dense.count == p.dense.capacity) {
        auto status = resize_pool(c, grow(p.dense.capacity, p.dense.count + 1, w->config.max_entities));
        if (status != ECS_OK)
            return status;
    }
    uint32_t row = p.dense.count++;
    p.dense.entities[row] = e;
    p.indices[e.index] = row + 1;
    initialize_row(p.values, c, row, initial);
    ++w->version;
    return ECS_OK;
}
EcsStatus ecs_remove(EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!ecs_alive(w, e) || component >= w->component_count)
        return ECS_INVALID;
    if (!ecs_has(w, e, component))
        return ECS_NOT_FOUND;
    if (!mutable_world(w))
        return ECS_LIMIT;
    auto &c = w->components[component];
    if (c.desc.storage == ECS_ARCHETYPE)
        return migrate(w, e, w->tables[w->locations[e.index].table].mask & ~ecs_bit(component), none,
                       nullptr);
    erase_sparse(c, e.index);
    ++w->version;
    return ECS_OK;
}

static bool table_matches(const EcsWorld *w, const EcsQuery &q, const Table &t) {
    EcsMask required = q.required & ~w->sparse_mask, excluded = q.excluded & ~w->sparse_mask;
    return (t.mask & required) == required && !(t.mask & excluded);
}
static bool sparse_matches(const EcsWorld *w, const EcsQuery &q, EcsEntity e) {
    for (EcsMask m = q.required & w->sparse_mask; m; m &= m - 1)
        if (!w->components[first_bit(m)].sparse.indices[e.index])
            return false;
    for (EcsMask m = q.excluded & w->sparse_mask; m; m &= m - 1)
        if (w->components[first_bit(m)].sparse.indices[e.index])
            return false;
    return true;
}
EcsStatus ecs_query_begin(EcsWorld *w, EcsMask required, EcsMask excluded, EcsQuery *out) {
    if (!w || !out || !valid_mask(w, required | excluded) || (required & excluded))
        return ECS_INVALID;
    EcsQuery q{w, w->version, required, excluded, 0, 0, none, 0};
    uint32_t shortest = UINT32_MAX;
    for (EcsMask m = required & w->sparse_mask; m; m &= m - 1) {
        uint32_t c = first_bit(m);
        uint32_t count = w->components[c].sparse.dense.count;
        if (q.sparse_driver == none || count < shortest) {
            q.sparse_driver = c;
            shortest = count;
        }
    }
    *out = q;
    return ECS_OK;
}
static void batch(EcsQuery &q, EcsBatch *out, uint32_t table, uint32_t row, uint32_t count) {
    *out = {q.world->tables[table].dense.entities + row, count, q.world, q.version, table, row, none};
}
EcsStatus ecs_query_next(EcsQuery *query, EcsBatch *out) {
    if (!query || !query->world || !out)
        return ECS_INVALID;
    *out = {};
    auto &q = *query;
    auto *w = q.world;
    if (q.version != w->version)
        return ECS_STALE;
    if (q.sparse_driver != none) {
        const auto &pool = w->components[q.sparse_driver].sparse.dense;
        if (q.required == ecs_bit(q.sparse_driver) && !q.excluded) {
            if (q.offset >= pool.count)
                return ECS_END;
            const uint32_t row = q.offset;
            q.offset = pool.count;
            *out = {pool.entities + row, pool.count - row, w, q.version, none, row, q.sparse_driver};
            return ECS_OK;
        }
        while (q.offset < pool.count) {
            EcsEntity e = pool.entities[q.offset++];
            const auto &l = w->locations[e.index];
            if (table_matches(w, q, w->tables[l.table]) && sparse_matches(w, q, e)) {
                batch(q, out, l.table, l.row, 1);
                return ECS_OK;
            }
        }
        return ECS_END;
    }
    const bool filtered = (q.excluded & w->sparse_mask) != 0;
    while (q.archetype < w->table_count) {
        const auto &t = w->tables[q.archetype];
        if (q.row >= t.dense.count || !table_matches(w, q, t)) {
            ++q.archetype;
            q.row = 0;
            continue;
        }
        if (!filtered) {
            uint32_t row = q.row;
            q.row = t.dense.count;
            batch(q, out, q.archetype, row, t.dense.count - row);
            return ECS_OK;
        }
        while (q.row < t.dense.count && !sparse_matches(w, q, t.dense.entities[q.row]))
            ++q.row;
        uint32_t begin = q.row;
        while (q.row < t.dense.count && sparse_matches(w, q, t.dense.entities[q.row]))
            ++q.row;
        if (q.row != begin) {
            batch(q, out, q.archetype, begin, q.row - begin);
            return ECS_OK;
        }
    }
    return ECS_END;
}
void *ecs_batch_column(const EcsBatch *b, EcsComponent c, size_t *stride) {
    if (stride)
        *stride = 0;
    if (!b || !b->world || !b->count)
        return nullptr;
    auto *w = b->world;
    if (b->version != w->version || c >= w->component_count)
        return nullptr;
    if (b->sparse_driver != none) {
        if (b->archetype != none || b->sparse_driver != c || !(w->sparse_mask & ecs_bit(c)))
            return nullptr;
        const auto &component = w->components[c];
        const auto &pool = component.sparse;
        if (!component.stride || b->row >= pool.dense.count || b->count > pool.dense.count - b->row ||
            b->entities != pool.dense.entities + b->row)
            return nullptr;
        if (stride)
            *stride = component.stride;
        return at(pool.values, component.stride, b->row);
    }
    if (b->archetype >= w->table_count)
        return nullptr;
    auto &t = w->tables[b->archetype];
    if (b->row >= t.dense.count || b->count > t.dense.count - b->row ||
        b->entities != t.dense.entities + b->row)
        return nullptr;
    const auto &component = w->components[c];
    if (!component.stride)
        return nullptr;
    if (component.desc.storage == ECS_SPARSE) {
        if (b->count != 1)
            return nullptr;
        void *value = ecs_get(w, b->entities[0], c);
        if (value && stride)
            *stride = component.stride;
        return value;
    }
    if (!(t.mask & ecs_bit(c)))
        return nullptr;
    if (stride)
        *stride = component.stride;
    return at(t.columns[c], component.stride, b->row);
}
static void add_bytes(size_t &total, size_t count, size_t size) {
    size_t bytes{};
    if (!multiply(count, size, &bytes) || bytes > SIZE_MAX - total)
        total = SIZE_MAX;
    else
        total += bytes;
}
EcsStats ecs_stats(const EcsWorld *w) {
    if (!w)
        return {};
    EcsStats stats{w->live, w->component_count, w->table_count, sizeof(EcsWorld)};
    add_bytes(stats.allocated_bytes, w->config.max_entities, sizeof(Location));
    add_bytes(stats.allocated_bytes, w->config.max_archetypes, sizeof(Table));
    add_bytes(stats.allocated_bytes, w->hash_capacity, sizeof(uint32_t));
    for (uint32_t i = 0; i < w->table_count; ++i) {
        const auto &t = w->tables[i];
        add_bytes(stats.allocated_bytes, t.dense.capacity, sizeof(EcsEntity));
        for (EcsMask m = t.mask; m; m &= m - 1)
            add_bytes(stats.allocated_bytes, t.dense.capacity, w->components[first_bit(m)].stride);
    }
    for (EcsMask m = w->sparse_mask; m; m &= m - 1) {
        const auto &c = w->components[first_bit(m)];
        add_bytes(stats.allocated_bytes, w->config.max_entities, sizeof(uint32_t));
        add_bytes(stats.allocated_bytes, c.sparse.dense.capacity, sizeof(EcsEntity));
        add_bytes(stats.allocated_bytes, c.sparse.dense.capacity, c.stride);
    }
    return stats;
}
} // namespace veingine
