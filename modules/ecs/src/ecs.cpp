#include "detail.hpp"

namespace veingine::ecs {

bool ecs_lock_structure(EcsWorld *w) {
    if (!w || !allowed_world(w) || w->structure_locked)
        return false;
    w->structure_locked = true;
    return true;
}
void ecs_unlock_structure(EcsWorld *w) {
    if (w&&allowed_barrier()&&!w->read_locked)
        w->structure_locked = false;
}
bool ecs_lock_read(EcsWorld *w) {
    if(!ecs_lock_structure(w))return false;
    w->read_locked=true;
    return true;
}
void ecs_unlock_read(EcsWorld *w) {
    if(w&&allowed_barrier()&&w->read_locked){
        w->read_locked=false;
        w->structure_locked=false;
    }
}

EcsWorld *ecs_create(EcsConfig config) {
    if (!allowed_barrier()||!config.max_entities || !config.max_components || !config.max_archetypes)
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
        w->locations[i] = {1, none, i == config.max_entities - 1 ? none : i + 1};
    w->table_count = 1;
    w->tables[0].hash = hash_types({});
    w->table_hash[hash_slot(w, {}, w->tables[0].hash)] = 1;
    return w;
}

void ecs_destroy(EcsWorld *w) {
    if (!w||!allowed_barrier()||w->structure_locked)
        return;
    if (w->tables)
        for (uint32_t i = 0; i < w->table_count; ++i)
            release_table(w->tables[i]);
    for (uint32_t i = 0; i < w->component_count; ++i) {
        auto &component = w->components[i];
        for (uint32_t j = 0; j < component.requirement_count; ++j)
            memory::free_aligned(const_cast<void *>(component.requirements[j].value));
        free(component.requirements);
        auto &pool = component.sparse;
        if (pool.pages) {
            for (size_t i = 0; i < page_count(w); ++i)
                free(pool.pages[i]);
            free(pool.pages);
        }
        memory::free_aligned(pool.values);
        free(pool.dense.entities);
    }
    free(w->require_queue);
    free(w->require_marks);
    free(w->scratch);
    free(w->active_sparse);
    free(w->components);
    free(w->table_hash);
    free(w->tables);
    free(w->locations);
    free(w);
}

static void add_bytes(size_t &total, size_t count, size_t size) {
    size_t bytes{};
    if (!multiply(count, size, &bytes) || bytes > SIZE_MAX - total)
        total = SIZE_MAX;
    else
        total += bytes;
}
EcsConfig ecs_config(const EcsWorld *w) { return w ? w->config : EcsConfig{}; }
uint32_t ecs_entity_count(const EcsWorld *w){return w?w->live:0;}
uint32_t ecs_available_entities(const EcsWorld *w){return w?w->free_count:0;}
EcsStats ecs_stats(const EcsWorld *w) {
    if (!w)
        return {};
    EcsStats stats{w->live, w->component_count, w->table_count, sizeof(EcsWorld)};
    add_bytes(stats.allocated_bytes, w->config.max_entities, sizeof(Location));
    add_bytes(stats.allocated_bytes, w->config.max_archetypes, sizeof(Table));
    add_bytes(stats.allocated_bytes, w->hash_capacity, sizeof(uint32_t));
    add_bytes(stats.allocated_bytes, w->component_capacity, sizeof(Component) + 2 * sizeof(EcsComponent));
    add_bytes(stats.allocated_bytes, w->require_capacity, sizeof(Requirement) + sizeof(uint32_t));
    for (uint32_t i = 0; i < w->table_count; ++i) {
        const auto &t = w->tables[i];
        add_bytes(stats.allocated_bytes, t.count, sizeof(EcsComponent) + (t.columns ? sizeof(void *) : 0));
        add_bytes(stats.allocated_bytes, t.dense.capacity, sizeof(EcsEntity));
        for (uint32_t j = 0; j < t.count; ++j)
            add_bytes(stats.allocated_bytes, t.dense.capacity, w->components[t.ids[j]].stride);
    }
    for (uint32_t i = 0; i < w->component_count; ++i) {
        const auto &c = w->components[i];
        add_bytes(stats.allocated_bytes, c.requirement_count, sizeof(Requirement));
        for (uint32_t j = 0; j < c.requirement_count; ++j)
            if (c.requirements[j].value)
                add_bytes(stats.allocated_bytes, w->components[c.requirements[j].type].desc.size, 1);
        if (c.desc.storage != ECS_SPARSE)
            continue;
        if (c.sparse.pages)
            add_bytes(stats.allocated_bytes, page_count(w), sizeof(uint32_t *));
        add_bytes(stats.allocated_bytes, c.sparse.index_bytes, 1);
        add_bytes(stats.allocated_bytes, c.sparse.dense.capacity, sizeof(EcsEntity));
        add_bytes(stats.allocated_bytes, c.sparse.dense.capacity, c.stride);
    }
    return stats;
}

} // namespace veingine::ecs
