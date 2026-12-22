#pragma once
#include "veingine/scene/transform.hpp"
#include <stdint.h>

namespace veingine::editor {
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
void document_destroy(Document *);
// Borrowed world for read/extraction and separately registered runtime components.
// Authored fields must only be changed through document API; runtime entities are not authored.
// A successful load replaces the world. Reacquire borrowed pointers after edits.
ecs::EcsWorld *document_world(Document *);
const scene::SceneComponents &document_scene(const Document *);
uint64_t document_revision(const Document *);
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
bool document_load(Document *, const char *path);
} // namespace veingine::editor
