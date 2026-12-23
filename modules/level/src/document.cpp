#include "document_detail.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::level {
namespace detail {
void release(State &s) {
    scene::hierarchy_destroy(s.hierarchy);
    ecs::ecs_destroy(s.world);
    free(s.index);
    free(s.custom_ids);
    s = {};
}
static int compare_schema_keys(const void *a, const void *b) {
    return strcmp((*static_cast<const veingine::schema::Schema *const *>(a))->key,
                  (*static_cast<const veingine::schema::Schema *const *>(b))->key);
}
static bool unique_schema_keys(const veingine::schema::Schema *custom, uint32_t count) {
    if (count < 2)
        return true;
    if (size_t(count) > SIZE_MAX / sizeof(const veingine::schema::Schema *))
        return false;
    auto **ordered = static_cast<const veingine::schema::Schema **>(
        malloc(size_t(count) * sizeof(const veingine::schema::Schema *)));
    if (!ordered)
        return false;
    for (uint32_t i = 0; i < count; ++i)
        ordered[i] = &custom[i];
    qsort(ordered, count, sizeof(*ordered), compare_schema_keys);
    bool unique = true;
    for (uint32_t i = 1; i < count; ++i)
        if (!strcmp(ordered[i - 1]->key, ordered[i]->key)) {
            unique = false;
            break;
        }
    free(ordered);
    return unique;
}
bool create_state(State &s, uint32_t capacity, uint32_t extra_entities, uint32_t extra_components,
                  uint32_t extra_archetypes, const veingine::schema::Schema *custom, uint32_t custom_count) {
    if (!capacity || size_t(capacity) > SIZE_MAX / sizeof(Index) || extra_entities > UINT32_MAX - capacity ||
        extra_components > UINT32_MAX - 6 || custom_count > UINT32_MAX - 6 - extra_components ||
        extra_archetypes > UINT32_MAX - 2 || capacity + extra_entities > UINT32_MAX / 2 ||
        (custom_count && (!custom || size_t(custom_count) > SIZE_MAX / sizeof(ecs::EcsComponent))))
        return false;
    for (uint32_t i = 0; i < custom_count; ++i) {
        const auto &schema = custom[i];
        if (!veingine::schema::schema_valid(schema) || (schema.required&&!veingine::schema::schema_default_valid(schema)) || schema.storage.size >= SIZE_MAX - s.snapshot_bytes)
            return false;
        for (const auto &builtin : builtins)
            if (!strcmp(schema.key, builtin.key))
                return false;
        s.snapshot_bytes += schema.storage.size + 1;
    }
    if (!unique_schema_keys(custom, custom_count))
        return false;
    const uint32_t authored = document_authored_archetype_capacity(capacity, custom, custom_count);
    if (!authored || authored > UINT32_MAX - 1 - extra_archetypes)
        return false;
    s.world = ecs::ecs_create({capacity + extra_entities, 6 + custom_count + extra_components,
                               uint32_t(1 + authored + extra_archetypes)});
    s.hierarchy = scene::hierarchy_create(capacity + extra_entities);
    s.index = static_cast<Index *>(malloc(size_t(capacity) * sizeof(Index)));
    s.custom_ids =
        custom_count
            ? static_cast<ecs::EcsComponent *>(malloc(size_t(custom_count) * sizeof(ecs::EcsComponent)))
            : nullptr;
    s.capacity = capacity;
    s.custom = custom;
    s.custom_count = custom_count;
    if (!s.world || !s.hierarchy || !s.index || (custom_count && !s.custom_ids) ||
        scene::scene_register(s.world, &s.scene) != ecs::ECS_OK ||
        ecs::ecs_register(s.world, builtins[identity_schema].storage, &s.metadata) != ecs::ECS_OK ||
        ecs::ecs_register(s.world, builtins[mesh_schema].storage, &s.mesh) != ecs::ECS_OK ||
        ecs::ecs_require(s.world, s.metadata, s.scene.local, builtins[transform_schema].initial) != ecs::ECS_OK ||
        ecs::ecs_reserve(s.world, {&s.metadata, 1}, capacity) != ecs::ECS_OK) {
        release(s);
        return false;
    }
    for (uint32_t i = 0; i < custom_count; ++i)
        if (ecs::ecs_register(s.world, custom[i].storage, &s.custom_ids[i]) != ecs::ECS_OK) {
            release(s);
            return false;
        }
    return true;
}
static uint32_t lower_bound(const State &s, ObjectId id) {
    uint32_t low = 0, high = s.count;
    while (low < high) {
        const uint32_t mid = low + (high - low) / 2;
        if (s.index[mid].id < id)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}
static bool find(const State &s, ObjectId id, uint32_t *slot) {
    if (!id)
        return false;
    const uint32_t at = lower_bound(s, id);
    if (at == s.count || s.index[at].id != id)
        return false;
    *slot = at;
    return true;
}
static bool entity_for(const State &s, ObjectId id, ecs::EcsEntity *out) {
    uint32_t at{};
    if (!out || !find(s, id, &at))
        return false;
    *out = s.index[at].entity;
    return true;
}
static const Metadata *metadata(const State &s, ecs::EcsEntity entity) {
    return static_cast<const Metadata *>(ecs::ecs_get_const(s.world, entity, s.metadata));
}
static const scene::Parent *parent(const State &s, ecs::EcsEntity entity) {
    return static_cast<const scene::Parent *>(ecs::ecs_get_const(s.world, entity, s.scene.parent));
}
bool read_at(const State &s, uint32_t at, Object *out) {
    if (!out || at >= s.count)
        return false;
    const auto entity = s.index[at].entity;
    const auto *meta = metadata(s, entity);
    const auto *local =
        static_cast<const scene::Transform *>(ecs::ecs_get_const(s.world, entity, s.scene.local));
    const auto *link = parent(s, entity);
    if (!meta || !local || !link || meta->id != s.index[at].id)
        return false;
    Object result{};
    result.id = meta->id;
    result.transform = *local;
    if (link->entity.generation) {
        const auto *p = metadata(s, link->entity);
        if (!p)
            return false;
        result.parent = p->id;
    }
    memcpy(result.name, meta->name, sizeof(result.name));
    const auto *mesh = static_cast<const MeshPath *>(ecs::ecs_get_const(s.world, entity, s.mesh));
    if (mesh)
        memcpy(result.mesh, mesh->path, sizeof(result.mesh));
    *out = result;
    return true;
}
static bool string_length(const char *s, size_t capacity, size_t *n) {
    const auto *end = static_cast<const char *>(memchr(s, 0, capacity));
    if (!end)
        return false;
    *n = size_t(end - s);
    return true;
}
static bool mesh_valid(const char *path, size_t n) {
    if (!n)
        return true;
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i < n && (path[i] == '\\' || path[i] == ':'))
            return false;
        if (i == n || path[i] == '/') {
            size_t len = i - start;
            if (!len || (len == 1 && path[start] == '.') ||
                (len == 2 && path[start] == '.' && path[start + 1] == '.'))
                return false;
            start = i + 1;
        }
    }
    return true;
}
bool validated(const Object &input, Object *out) {
    size_t mesh_size{};
    Metadata name{};
    MeshPath mesh{};
    if (!input.name[0] ||
        !veingine::schema::property_parse(builtins[identity_schema].properties[0], &name, input.name) ||
        !veingine::schema::property_parse(builtins[mesh_schema].properties[0], &mesh, input.mesh) ||
        !string_length(mesh.path, sizeof(mesh.path), &mesh_size) || !mesh_valid(mesh.path, mesh_size) ||
        !veingine::schema::schema_value_valid(builtins[transform_schema],&input.transform))
        return false;
    Object result{};
    result.id = input.id;
    result.parent = input.parent;
    result.transform = input.transform;
    memcpy(result.name, name.name, sizeof(result.name));
    memcpy(result.mesh, mesh.path, sizeof(result.mesh));
    *out = result;
    return true;
}
bool resolve_parent(const State &s, ObjectId id, scene::Parent *link) {
    *link = {};
    return id == 0 || entity_for(s, id, &link->entity);
}
static Metadata make_metadata(const Object &o) {
    Metadata meta{};
    meta.id = o.id;
    memcpy(meta.name, o.name, sizeof(meta.name));
    return meta;
}
bool insert(State &s, const Object &o, bool mesh_present, const unsigned char *data) {
    if (!o.id || s.count == s.capacity)
        return false;
    const uint32_t at = lower_bound(s, o.id);
    if (at != s.count && s.index[at].id == o.id)
        return false;
    scene::Parent link{};
    scene::GlobalTransform global{};
    if (!resolve_parent(s, o.parent, &link) || !scene::transform_matrix(o.transform, &global.matrix))
        return false;
    if (link.entity.generation) {
        const auto *pg = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_get_const(s.world, link.entity, s.scene.global));
        if (!pg || !scene::matrix_compose(pg->matrix, global.matrix, &global.matrix))
            return false;
    }
    ecs::EcsEntity entity{};
    if (ecs::ecs_spawn(s.world, {&s.metadata, 1}, &entity) != ecs::ECS_OK)
        return false;
    const auto meta = make_metadata(o);
    if (ecs::ecs_set(s.world, entity, s.metadata, &meta) != ecs::ECS_OK ||
        ecs::ecs_set(s.world, entity, s.scene.local, &o.transform) != ecs::ECS_OK ||
        ecs::ecs_set(s.world, entity, s.scene.parent, &link) != ecs::ECS_OK ||
        ecs::ecs_set(s.world, entity, s.scene.global, &global) != ecs::ECS_OK) {
        ecs::ecs_despawn(s.world, entity);
        return false;
    }
    MeshPath mesh{};
    memcpy(mesh.path, o.mesh, sizeof(mesh.path));
    if (mesh_present && ecs::ecs_add(s.world, entity, s.mesh, &mesh) != ecs::ECS_OK) {
        ecs::ecs_despawn(s.world, entity);
        return false;
    }
    for (uint32_t i = 0; i < s.custom_count; ++i) {
        const auto &schema = s.custom[i];
        const bool present = data ? *data != 0 : schema.required;
        const void *value = data ? data + 1 : schema.initial;
        if (present && ecs::ecs_add(s.world, entity, s.custom_ids[i], value) != ecs::ECS_OK) {
            ecs::ecs_despawn(s.world, entity);
            return false;
        }
        if (data)
            data += 1 + (present ? schema.storage.size : 0);
    }
    memmove(s.index + at + 1, s.index + at, size_t(s.count - at) * sizeof(Index));
    s.index[at] = {o.id, entity};
    ++s.count;
    return true;
}
static void restore_mesh_membership(State &s, ecs::EcsEntity e, bool before_present, bool after_present,
                                    const Object &before) {
    if (before_present && !after_present) {
        MeshPath mesh{};
        memcpy(mesh.path, before.mesh, sizeof(mesh.path));
        // Sparse removal retains dense capacity and the allocated index page,
        // so restoring this membership needs no allocation.
        ecs::ecs_add(s.world, e, s.mesh, &mesh);
    } else if (!before_present && after_present)
        ecs::ecs_remove(s.world, e, s.mesh);
}
static bool edit(State &s, const Object &o, bool mesh_present) {
    uint32_t at{};
    scene::Parent new_parent{};
    Object before{};
    if (o.id == o.parent || !find(s, o.id, &at) || !read_at(s, at, &before) ||
        !resolve_parent(s, o.parent, &new_parent))
        return false;
    const auto e = s.index[at].entity;
    const bool had_mesh = ecs::ecs_has(s.world, e, s.mesh);
    if (mesh_present && !had_mesh && ecs::ecs_add(s.world, e, s.mesh, nullptr) != ecs::ECS_OK)
        return false;
    if (!mesh_present && had_mesh && ecs::ecs_remove(s.world, e, s.mesh) != ecs::ECS_OK)
        return false;
    auto *local = static_cast<scene::Transform *>(ecs::ecs_get(s.world, e, s.scene.local));
    auto *link = static_cast<scene::Parent *>(ecs::ecs_get(s.world, e, s.scene.parent));
    auto *meta = static_cast<Metadata *>(ecs::ecs_get(s.world, e, s.metadata));
    if (!local || !link || !meta) {
        restore_mesh_membership(s, e, had_mesh, mesh_present, before);
        return false;
    }
    const scene::Parent previous = *link;
    const bool transform_changed =
        memcmp(local, &o.transform, sizeof(*local)) != 0 || before.parent != o.parent;
    if (transform_changed) {
        *local = o.transform;
        *link = new_parent;
        // Hierarchy publishes no GlobalTransform until the complete traversal succeeds.
        if (scene::hierarchy_update(s.hierarchy, s.world, s.scene) != scene::HIERARCHY_OK) {
            *local = before.transform;
            *link = previous;
            restore_mesh_membership(s, e, had_mesh, mesh_present, before);
            return false;
        }
    }
    *meta = make_metadata(o);
    if (mesh_present) {
        MeshPath mesh{};
        memcpy(mesh.path, o.mesh, sizeof(mesh.path));
        return ecs::ecs_set(s.world, e, s.mesh, &mesh) == ecs::ECS_OK;
    }
    return true;
}
static bool remove(State &s, ObjectId id) {
    uint32_t at{};
    if (!find(s, id, &at))
        return false;
    const auto e = s.index[at].entity;
    // A runtime child is also a reference to this entity. Traverse contiguous
    // parent columns once rather than performing a sparse lookup per object.
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(s.world, {&s.scene.parent, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t stride{};
        auto *links =
            static_cast<const scene::Parent *>(ecs::ecs_batch_column(&batch, s.scene.parent, &stride));
        if (!links || stride != sizeof(scene::Parent))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            if (links[i].entity.index == e.index && links[i].entity.generation == e.generation)
                return false;
    }
    if (status != ecs::ECS_END)
        return false;
    if (ecs::ecs_despawn(s.world, e) != ecs::ECS_OK)
        return false;
    --s.count;
    memmove(s.index + at, s.index + at + 1, size_t(s.count - at) * sizeof(Index));
    return true;
}
} // namespace detail
using namespace detail;
// A recycled allocation/world pointer must never validate an earlier preview.
static uint64_t next_document_identity;
uint64_t detail::allocate_document_identity() {
    uint64_t id = __atomic_load_n(&next_document_identity, __ATOMIC_RELAXED);
    while (id != UINT64_MAX)
        if (__atomic_compare_exchange_n(&next_document_identity, &id, id + 1, false, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED))
            return id + 1;
    return 0;
}

uint32_t document_authored_archetype_capacity(uint32_t capacity, const veingine::schema::Schema *custom,
                                              uint32_t count) {
    if (!capacity || (count && !custom))
        return 0;
    uint32_t archetypes = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const auto storage = custom[i].storage.storage;
        if (storage != ecs::ECS_ARCHETYPE && storage != ecs::ECS_SPARSE)
            return 0;
        archetypes += storage == ecs::ECS_ARCHETYPE;
    }
    const uint64_t linear = uint64_t(capacity) * (uint64_t(archetypes) + 1);
    const uint64_t combinations = archetypes < 32 ? UINT64_C(1) << archetypes : UINT64_MAX;
    // Reserve all signatures for small schema sets (at most 4096 slots);
    // for wider sets use a capacity-proportional bounded ECS table budget.
    // ECS tables persist, and exceeding the budget rejects insertion safely.
    const uint64_t authored = combinations <= 4096 || combinations < linear ? combinations : linear;
    return authored < UINT32_MAX ? uint32_t(authored) : 0;
}
Document *document_create(uint32_t max_objects, uint32_t history_limit) {
    return document_create(max_objects, history_limit, 0, 0, 0);
}
Document *document_create(uint32_t max_objects, uint32_t history_limit, uint32_t extra_entities,
                          uint32_t extra_components, uint32_t extra_archetypes) {
    return document_create(max_objects, history_limit, extra_entities, extra_components, extra_archetypes,
                           nullptr, 0);
}
Document *document_create(uint32_t max_objects, uint32_t history_limit, uint32_t extra_entities,
                          uint32_t extra_components, uint32_t extra_archetypes,
                          const veingine::schema::Schema *custom, uint32_t custom_count) {
    if (!max_objects || size_t(history_limit) > SIZE_MAX / sizeof(Change))
        return nullptr;
    auto *d = static_cast<Document *>(calloc(1, sizeof(Document)));
    if (!d)
        return nullptr;
    d->identity = allocate_document_identity();
    d->world_generation = d->identity;
    if (!d->identity) {
        free(d);
        return nullptr;
    }
    d->history_limit = history_limit;
    d->extra_entities = extra_entities;
    d->extra_components = extra_components;
    d->extra_archetypes = extra_archetypes;
    d->next_id = 1;
    d->revision = 1;
    if (history_limit)
        d->history = static_cast<Change *>(calloc(history_limit, sizeof(Change)));
    if ((history_limit && !d->history) ||
        !create_state(d->state, max_objects, extra_entities, extra_components, extra_archetypes, custom,
                      custom_count)) {
        // The document has not been published and its history ring is empty.
        // Init failure cleanup must not depend on the public preview guard.
        release(d->state);
        free(d->history);
        free(d);
        return nullptr;
    }
    return d;
}
static void release_change(Change &c) {
    free(c.before_data);
    free(c.after_data);
    c = {};
}
void detail::clear_history(Document *d) {
    if (d->history)
        for (uint32_t i = 0; i < d->history_limit; ++i)
            release_change(d->history[i]);
    d->history_head = d->history_count = d->cursor = 0;
}
void document_destroy(Document *d) {
    if (!d || d->preview_active)
        return;
    release(d->state);
    clear_history(d);
    free(d->history);
    free(d);
}
ecs::EcsWorld *document_world(Document *d) { return d ? d->state.world : nullptr; }
const scene::SceneComponents &document_scene(const Document *d) {
    static constexpr scene::SceneComponents empty{};
    return d ? d->state.scene : empty;
}
uint64_t document_world_generation(const Document *d) { return d ? d->world_generation : 0; }
uint64_t document_revision(const Document *d) { return d ? d->revision : 0; }
uint32_t document_count(const Document *d) { return d ? d->state.count : 0; }
bool document_get(const Document *d, ObjectId id, Object *out) {
    uint32_t at{};
    return d && find(d->state, id, &at) && read_at(d->state, at, out);
}
bool document_object_at(const Document *d, uint32_t at, Object *out) {
    return d && read_at(d->state, at, out);
}
bool document_entity(const Document *d, ObjectId id, ecs::EcsEntity *out) {
    return d && entity_for(d->state, id, out);
}
bool detail::mutable_document(const Document *d) {
    return d && !d->preview_active && d->revision != UINT64_MAX;
}
static uint32_t history_slot(const Document *d, uint32_t cursor) {
    return static_cast<uint32_t>((uint64_t(d->history_head) + cursor) % d->history_limit);
}
static void record(Document *d, Change c) {
    if (!d->history_limit) {
        release_change(c);
        return;
    }
    for (uint32_t i = d->cursor; i < d->history_count; ++i)
        release_change(d->history[history_slot(d, i)]);
    d->history_count = d->cursor;
    if (d->history_count == d->history_limit) {
        release_change(d->history[d->history_head]);
        d->history_head = (d->history_head + 1) % d->history_limit;
        --d->history_count;
    }
    d->history[history_slot(d, d->history_count++)] = c;
    d->cursor = d->history_count;
}
static bool capture(const State &s, ObjectId id, unsigned char **out, size_t *out_size) {
    ecs::EcsEntity entity{};
    if (!entity_for(s, id, &entity))
        return false;
    *out = nullptr;
    *out_size = 0;
    // Keep one marker per schema, but copy bytes only for actual membership.
    // The prevalidated worst-case snapshot size bounds the sum below.
    size_t bytes_needed = s.custom_count;
    bool any = false;
    for (uint32_t i = 0; i < s.custom_count; ++i) {
        const auto &schema = s.custom[i];
        if (ecs::ecs_has(s.world, entity, s.custom_ids[i])) {
            any = true;
            bytes_needed += schema.storage.size;
        } else if (schema.required)
            return false;
    }
    // A null snapshot means normal insertion defaults; if nothing is present,
    // the required set is necessarily empty and those defaults are equivalent.
    if (!any)
        return true;
    auto *bytes = static_cast<unsigned char *>(malloc(bytes_needed));
    if (!bytes)
        return false;
    size_t off = 0;
    for (uint32_t i = 0; i < s.custom_count; ++i) {
        const auto size = s.custom[i].storage.size;
        const auto component = s.custom_ids[i];
        const bool present = ecs::ecs_has(s.world, entity, component);
        bytes[off++] = present;
        if (present && size) {
            const void *value = ecs::ecs_get_const(s.world, entity, component);
            if (!value) {
                free(bytes);
                return false;
            }
            memcpy(bytes + off, value, size);
            off += size;
        }
    }
    *out = bytes;
    *out_size = bytes_needed;
    return true;
}
size_t document_history_payload_bytes(const Document *d) {
    size_t bytes = 0;
    if (d)
        for (uint32_t i = 0; i < d->history_count; ++i) {
            const auto &c = d->history[history_slot(d, i)];
            // The allocations coexist in this address space, so their summed
            // requested sizes cannot exceed SIZE_MAX.
            bytes += c.before_bytes + c.after_bytes;
        }
    return bytes;
}
const veingine::schema::Schema *detail::schema_at(const State &s, uint32_t schema) {
    if (schema < builtin_count)
        return &builtins[schema];
    schema -= builtin_count;
    return schema < s.custom_count ? &s.custom[schema] : nullptr;
}
ecs::EcsComponent detail::component_at(const State &s, uint32_t schema) {
    switch (schema) {
    case identity_schema:
        return s.metadata;
    case parent_schema:
        return s.scene.parent;
    case transform_schema:
        return s.scene.local;
    case mesh_schema:
        return s.mesh;
    default:
        return s.custom_ids[schema - builtin_count];
    }
}
uint32_t document_schema_count(const Document *d) { return d ? builtin_count + d->state.custom_count : 0; }
const veingine::schema::Schema *document_schema(const Document *d, uint32_t schema) {
    return d ? schema_at(d->state, schema) : nullptr;
}
bool document_component_id(const Document *d, uint32_t schema, ecs::EcsComponent *out) {
    if (!out || !document_schema(d, schema))
        return false;
    *out = component_at(d->state, schema);
    return true;
}
bool document_component_present(const Document *d, ObjectId id, uint32_t schema) {
    ecs::EcsEntity e{};
    return d && schema_at(d->state, schema) && entity_for(d->state, id, &e) &&
           ecs::ecs_has(d->state.world, e, component_at(d->state, schema));
}
const void *detail::schema_value(const State &s, ecs::EcsEntity e, uint32_t schema, ObjectId parent_id,
                                 ParentValue *parent_value) {
    if (schema == parent_schema) {
        parent_value->id = parent_id;
        return parent_value;
    }
    return ecs::ecs_get_const(s.world, e, component_at(s, schema));
}
bool document_property_text(const Document *d, ObjectId id, uint32_t schema, uint32_t property, char *out,
                            size_t capacity) {
    const auto *desc = document_schema(d, schema);
    ecs::EcsEntity entity{};
    if (!desc || property >= desc->property_count || !entity_for(d->state, id, &entity) ||
        !ecs::ecs_has(d->state.world, entity, component_at(d->state, schema)))
        return false;
    ParentValue parent_value{};
    ObjectId parent_id = 0;
    if (schema == parent_schema) {
        const auto *link = parent(d->state, entity);
        if (!link)
            return false;
        if (link->entity.generation) {
            const auto *meta = metadata(d->state, link->entity);
            if (!meta)
                return false;
            parent_id = meta->id;
        }
    }
    const auto *value = schema_value(d->state, entity, schema, parent_id, &parent_value);
    return value && veingine::schema::property_format(desc->properties[property], value, out, capacity);
}
static bool set_component(State &s, ObjectId id, uint32_t schema, bool present, const void *data) {
    ecs::EcsEntity e{};
    if (!entity_for(s, id, &e))
        return false;
    const auto component = component_at(s, schema);
    const bool exists = ecs::ecs_has(s.world, e, component);
    if (!present)
        return !exists || ecs::ecs_remove(s.world, e, component) == ecs::ECS_OK;
    return (exists ? ecs::ecs_set(s.world, e, component, data) : ecs::ecs_add(s.world, e, component, data)) ==
           ecs::ECS_OK;
}
static bool component_change(Document *d, ObjectId id, uint32_t schema, bool present, const void *data) {
    ecs::EcsEntity e{};
    const auto *desc = document_schema(d, schema);
    if (!mutable_document(d) || !desc || schema < mesh_schema || !entity_for(d->state, id, &e))
        return false;
    const auto component = component_at(d->state, schema);
    const bool exists = ecs::ecs_has(d->state.world, e, component);
    if (!present && (!exists || desc->required))
        return false;
    const size_t size = desc->storage.size;
    Change c{};
    c.action = Action::Component;
    c.before.id = c.after.id = id;
    c.schema = schema;
    c.before_present = exists;
    c.after_present = present;
    if (d->history_limit && size) {
        if (exists) {
            c.before_data = static_cast<unsigned char *>(malloc(size));
            const void *old = ecs::ecs_get_const(d->state.world, e, component);
            if (!c.before_data || !old) {
                release_change(c);
                return false;
            }
            memcpy(c.before_data, old, size);
            c.before_bytes = size;
        }
        if (present) {
            c.after_data = static_cast<unsigned char *>(malloc(size));
            if (!c.after_data) {
                release_change(c);
                return false;
            }
            c.after_bytes = size;
            if (data)
                memcpy(c.after_data, data, size);
            else
                memset(c.after_data, 0, size);
        }
    }
    if (!set_component(d->state, id, schema, present, data)) {
        release_change(c);
        return false;
    }
    record(d, c);
    ++d->revision;
    return true;
}
bool document_component_add(Document *d, ObjectId id, uint32_t schema) {
    const auto *desc = document_schema(d, schema);
    return desc && veingine::schema::schema_default_valid(*desc) && !document_component_present(d, id, schema) &&
           component_change(d, id, schema, true, desc->initial);
}
bool document_component_remove(Document *d, ObjectId id, uint32_t schema) {
    return component_change(d, id, schema, false, nullptr);
}
bool document_property_set(Document *d, ObjectId id, uint32_t schema, uint32_t property, const char *text) {
    const auto *desc = document_schema(d, schema);
    if (!mutable_document(d) || !desc || property >= desc->property_count || !text ||
        !document_component_present(d, id, schema))
        return false;
    const auto &field = desc->properties[property];
    if (schema < mesh_schema) {
        Object o{};
        if (!document_get(d, id, &o))
            return false;
        if (schema == identity_schema) {
            auto meta = make_metadata(o);
            if (!veingine::schema::property_parse(field, &meta, text))
                return false;
            memcpy(o.name, meta.name, sizeof(o.name));
        } else if (schema == parent_schema) {
            ParentValue value{o.parent};
            if (!veingine::schema::property_parse(field, &value, text))
                return false;
            o.parent = value.id;
        } else if (!veingine::schema::property_parse(field, &o.transform, text))
            return false;
        return document_edit(d, o);
    }
    ecs::EcsEntity e{};
    if (!entity_for(d->state, id, &e))
        return false;
    const auto size = desc->storage.size;
    const auto *old = ecs::ecs_get_const(d->state.world, e, component_at(d->state, schema));
    void *aligned{};const size_t alignment=desc->storage.alignment<sizeof(void *)?sizeof(void *):desc->storage.alignment;
    if(posix_memalign(&aligned,alignment,size)!=0)aligned=nullptr;
    auto *value=static_cast<unsigned char *>(aligned);
    if (!old || !value) {
        free(value);
        return false;
    }
    memcpy(value, old, size);
    bool ok = veingine::schema::property_parse(field, value, text)&&veingine::schema::schema_value_valid(*desc,value);
    if (ok && schema == mesh_schema) {
        auto *mesh = reinterpret_cast<const MeshPath *>(value);
        size_t length{};
        ok = string_length(mesh->path, sizeof(mesh->path), &length) && mesh_valid(mesh->path, length);
    }
    if (ok && memcmp(value, old, size))
        ok = component_change(d, id, schema, true, value);
    free(value);
    return ok;
}
bool document_add(Document *d, const Object &input, ObjectId *out) {
    Object o{};
    if (!mutable_document(d) || !out || d->next_id == UINT64_MAX || !validated(input, &o))
        return false;
    o.id = d->next_id;
    const bool mesh = o.mesh[0] != 0;
    if (!insert(d->state, o, mesh))
        return false;
    ++d->next_id;
    Change c{};
    c.action = Action::Add;
    c.after = o;
    c.after_present = mesh;
    record(d, c);
    ++d->revision;
    *out = o.id;
    return true;
}
bool document_duplicate(Document *d, ObjectId id, ObjectId *out) {
    Object o{};
    if (!mutable_document(d) || !out || d->next_id == UINT64_MAX || !document_get(d, id, &o))
        return false;
    Change c{};
    c.action = Action::Add;
    c.after_present = document_component_present(d, id, mesh_schema);
    if (!capture(d->state, id, &c.after_data, &c.after_bytes))
        return false;
    o.id = d->next_id;
    c.after = o;
    if (!insert(d->state, o, c.after_present, c.after_data)) {
        release_change(c);
        return false;
    }
    ++d->next_id;
    ++d->revision;
    record(d, c);
    *out = o.id;
    return true;
}
bool document_edit(Document *d, const Object &input) {
    Object before{}, o{};
    if (!mutable_document(d) || !validated(input, &o) || !document_get(d, o.id, &before))
        return false;
    if (before.parent == o.parent && !strcmp(before.name, o.name) && !strcmp(before.mesh, o.mesh) &&
        !memcmp(&before.transform, &o.transform, sizeof(o.transform)))
        return true;
    Change c{};
    c.action = Action::Edit;
    c.before = before;
    c.after = o;
    c.before_present = document_component_present(d, o.id, mesh_schema);
    c.after_present = strcmp(before.mesh, o.mesh) ? o.mesh[0] != 0 : c.before_present;
    if (!edit(d->state, o, c.after_present))
        return false;
    record(d, c);
    ++d->revision;
    return true;
}
bool document_remove(Document *d, ObjectId id) {
    Change c{};
    c.action = Action::Remove;
    if (!mutable_document(d) || !document_get(d, id, &c.before))
        return false;
    c.before_present = document_component_present(d, id, mesh_schema);
    if (d->history_limit && !capture(d->state, id, &c.before_data, &c.before_bytes))
        return false;
    if (!remove(d->state, id)) {
        release_change(c);
        return false;
    }
    record(d, c);
    ++d->revision;
    return true;
}
static bool apply(State &s, const Change &c, bool forward) {
    switch (c.action) {
    case Action::Add:
        return forward ? insert(s, c.after, c.after_present, c.after_data) : remove(s, c.after.id);
    case Action::Edit:
        return edit(s, forward ? c.after : c.before, forward ? c.after_present : c.before_present);
    case Action::Remove:
        return forward ? remove(s, c.before.id) : insert(s, c.before, c.before_present, c.before_data);
    case Action::Component:
        return set_component(s, c.before.id, c.schema, forward ? c.after_present : c.before_present,
                             forward ? c.after_data : c.before_data);
    }
    return false;
}
bool document_undo(Document *d) {
    if (!mutable_document(d) || !d->cursor ||
        !apply(d->state, d->history[history_slot(d, d->cursor - 1)], false))
        return false;
    --d->cursor;
    ++d->revision;
    return true;
}
bool document_redo(Document *d) {
    if (!mutable_document(d) || d->cursor == d->history_count ||
        !apply(d->state, d->history[history_slot(d, d->cursor)], true))
        return false;
    ++d->cursor;
    ++d->revision;
    return true;
}
} // namespace veingine::level
