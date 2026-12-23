#pragma once
#include "veingine/scene/transform.hpp"
#include "veingine/schema/schema.hpp"
#include <stdint.h>

namespace veingine::level {
using ObjectId = uint64_t;
struct Object {
    ObjectId id, parent;      // ID zero is reserved; parent zero means root.
    char name[64], mesh[192]; // UTF-8, NUL-terminated; optional relative mesh path.
    scene::Transform transform;
};
// All document and runtime ECS operations are owner-thread-only.
struct Document;
Document *document_create(uint32_t max_objects, uint32_t history_limit);
// Optional explicit capacity for runtime-only entities/types/archetypes (not saved).
// Authored object limit is unchanged; runtime users must rebind after load.
Document *document_create(uint32_t max_objects, uint32_t history_limit, uint32_t extra_entities,
                          uint32_t extra_components, uint32_t extra_archetypes);
// Schemas are borrowed immutable for the document lifetime, including load/undo.
Document *document_create(uint32_t max_objects, uint32_t history_limit, uint32_t extra_entities,
                          uint32_t extra_components, uint32_t extra_archetypes,
                          const veingine::schema::Schema *custom, uint32_t custom_count);
// Authored archetype budget excludes the empty ECS table and runtime variants.
// Returns zero if capacity or storage descriptors cannot be represented.
uint32_t document_authored_archetype_capacity(uint32_t max_objects, const veingine::schema::Schema *custom,
                                              uint32_t custom_count);
void document_destroy(Document *);
uint32_t document_schema_count(const Document *);
const veingine::schema::Schema *document_schema(const Document *, uint32_t schema);
// Actual ECS component ID for the current world. For builtin adapters (e.g.
// Parent) the native ECS layout differs from the inspector descriptor.
// Reacquire after a successful load; authored values are read-only to callers.
bool document_component_id(const Document *, uint32_t schema, ecs::EcsComponent *out);
// Requested dynamic history payload bytes (undo + redo), excluding fixed
// ring metadata and allocator overhead. No allocation; intended for diagnostics.
size_t document_history_payload_bytes(const Document *);
bool document_component_present(const Document *, ObjectId, uint32_t schema);
bool document_component_add(Document *, ObjectId, uint32_t schema);
bool document_component_remove(Document *, ObjectId, uint32_t schema);
bool document_property_text(const Document *, ObjectId, uint32_t schema, uint32_t property, char *out,
                            size_t capacity);
bool document_property_set(Document *, ObjectId, uint32_t schema, uint32_t property, const char *text);
// Duplicates a single entity and all of its authored components, assigning a fresh ID.
bool document_duplicate(Document *, ObjectId, ObjectId *out);
// Borrowed world for read/extraction and separately registered runtime components.
// Authored fields must only be changed through document API; runtime entities are not authored.
// A successful load replaces the world. Reacquire borrowed pointers after edits.
ecs::EcsWorld *document_world(Document *);
const scene::SceneComponents &document_scene(const Document *);
// Nonzero lifetime token for the current ECS world. Globally unique across
// documents and successful loads; ordinary edits never change it.
uint64_t document_world_generation(const Document *);
// Monotonic mutation revision for invalidating borrowed data and previews.
uint64_t document_revision(const Document *);
// Document-local authored history state; returns the previous token on undo
// and next token on redo. Distinct edits/branches/loads receive fresh tokens.
// This compares history states, not arbitrary independently equivalent content
// or the monotonic stable-ID allocator. Null returns zero.
uint64_t document_content_state(const Document *);
uint32_t document_count(const Document *);
bool document_get(const Document *, ObjectId, Object *);
bool document_object_at(const Document *, uint32_t index, Object *); // increasing stable ID
bool document_entity(const Document *, ObjectId, ecs::EcsEntity *);
// Add ignores input id and returns a freshly assigned stable ID. Remove is leaf-only.
// Invalid operations leave the document, revision and history unchanged.
bool document_add(Document *, const Object &, ObjectId *out);
bool document_edit(Document *, const Object &);
bool document_remove(Document *, ObjectId);
bool document_undo(Document *);
bool document_redo(Document *);
// Portable, versioned binary format; save replaces atomically in the same directory.
// Load validates a staging ECS world and replaces the document only on success.
bool document_save(const Document *, const char *path);
// Atomic creation only: an existing destination, including one created
// concurrently before publication, is never replaced.
bool document_save_new(const Document *, const char *path);
bool document_load(Document *, const char *path);
} // namespace veingine::level
