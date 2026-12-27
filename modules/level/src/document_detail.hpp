#pragma once
#include "veingine/level/document.hpp"
#include "veingine/scene/hierarchy.hpp"

namespace veingine::level::detail {
struct Metadata {
    ObjectId id;
    char name[64];
};
struct MeshPath {
    char path[192];
};
struct ParentValue {
    ObjectId id;
};
enum BuiltinSchema : uint32_t {
    identity_schema,
    parent_schema,
    transform_schema,
    mesh_schema,
    builtin_count
};
extern const veingine::schema::Schema builtins[builtin_count];
struct Index {
    ObjectId id;
    ecs::EcsEntity entity;
};
struct State {
    ecs::EcsWorld *world;
    scene::SceneComponents scene;
    scene::Hierarchy *hierarchy;
    ecs::EcsComponent metadata, mesh;
    const veingine::schema::Schema *custom;
    ecs::EcsComponent *custom_ids;
    uint32_t custom_count;
    size_t snapshot_bytes;
    Index *index; // Only stable-ID lookup; authored values live in ECS.
    uint32_t count, capacity;
};
enum class Action : uint8_t { Add, Edit, Remove, Component };
struct Change {
    Action action;
    uint64_t before_state, after_state;
    Object before, after;
    unsigned char *before_data, *after_data;
    size_t before_bytes, after_bytes;
    uint32_t schema;
    bool before_present, after_present;
};

// Shared document internals used only by the editor's persistence translation unit.
void release(State &);
bool create_state(State &, uint32_t capacity, uint32_t extra_entities, uint32_t extra_components,
                  uint32_t extra_archetypes, const veingine::schema::Schema *, uint32_t custom_count);
bool read_at(const State &, uint32_t at, Object *);
bool validated(const Object &, Object *);
bool resolve_parent(const State &, ObjectId, scene::Parent *);
// Borrowed validated native values in authored custom-schema order. The
// record reader can use this bounded view instead of compact history flags.
struct DecodedComponent { uint32_t index; const void *value; };
bool insert(State &, const Object &, bool mesh_present, const unsigned char *data = nullptr,
            const DecodedComponent *decoded = nullptr,uint32_t decoded_count=0);
const veingine::schema::Schema *schema_at(const State &, uint32_t schema);
ecs::EcsComponent component_at(const State &, uint32_t schema);
const void *schema_value(const State &, ecs::EcsEntity, uint32_t schema, ObjectId, ParentValue *);
bool mutable_document(const Document *);
void clear_history(Document *);
uint64_t allocate_document_identity();
} // namespace veingine::level::detail

namespace veingine::level {
struct Document {
    detail::State state;
    ObjectId next_id;
    uint64_t revision, content_state, identity, world_generation;
    bool preview_active;
    detail::Change *history;
    uint32_t history_limit, history_head, history_count, cursor;
    uint32_t extra_entities, extra_components, extra_archetypes;
};
} // namespace veingine::level
