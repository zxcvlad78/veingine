#pragma once
#include "veingine/ecs/component.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::schema {
// Descriptors are immutable and may be supplied by a project, not the inspector.
// One property describes one scalar (vectors/quaternions have multiple scalars).
enum class PropertyType : uint8_t { f32, f64, i32, u32, i64, u64, boolean, text };
struct Property {
    const char *key;
    const char *label;
    PropertyType type;
    size_t offset;
    size_t text_capacity; // Only for text; includes NUL.
    // Optional stable resource kind for a portable, normalized relative path.
    // Empty value means unassigned; non-text properties cannot declare a kind.
    // Schema.version must change when a kind changes incompatible semantics.
    const char *asset_kind{};
};
struct Schema {
    const char *key;
    const char *label;
    const Property *properties;
    const void *initial; // Full caller-owned POD value, or zero. Borrowed.
    ecs::EcsComponentDesc storage;
    uint32_t property_count;
    bool required; // Structural authored component: cannot be removed.
    // Optional native invariant, shared by every external consumer. Pure, trusted.
    // A C++ exception is treated as invalid. No callback side effects are rolled back.
    bool (*validate)(const void *){};
    uint32_t version{1}; // increment for incompatible semantic changes
};
// One schema associated with one actual world-local ECS component. Shared by
// ECSDB, networking and other consumers; not a second schema data structure.
struct ComponentBinding { const Schema *schema; ecs::EcsComponent component; };
// Descriptor validation rejects malformed/overlapping/out-of-bounds fields
// and invalid reflected defaults (finite scalar, boolean and UTF-8 text).
bool schema_valid(const Schema &);
bool property_format(const Property &, const void *component, char *out, size_t capacity);
bool property_parse(const Property &, void *component, const char *text);
// Validates the typed path and descriptor without constructing a component.
bool property_asset_path_valid(const Property &, const char *path);
// Native numeric adapter (e.g. Lua number): finite exact-width conversion,
// reject fractional/inexact integer values outside binary64 safe integer range.
bool property_number(const Property &,void *component,double value);
// Portable fixed-width component payload, in descriptor property order. Only
// reflected fields are represented; no padding, host pointers or ECS handles.
// A schema must be validated once before use. Text fields are fixed capacity,
// zero padded. Tags encode to zero bytes. Wire buffers must not alias native
// values. Decode validates primitive fields before writing; callers stage the
// result and call schema_value_valid for full native invariants.
bool schema_value_valid(const Schema &, const void *value);
// An absent initial value can mean author must explicitly supply fields.
// Consumers that automatically instantiate defaults must check this first.
bool schema_default_valid(const Schema &);
bool schema_wire_size(const Schema &, size_t *out);
uint64_t schema_wire_signature(const Schema &);
// Shared hash of a stable-key-sorted schema projection (ECSDB/net).
uint64_t schema_set_signature_begin(uint32_t count);
uint64_t schema_set_signature_add(uint64_t signature,const Schema &);
bool schema_wire_encode(const Schema &, const void *value, void *wire, size_t size);
bool schema_wire_decode(const Schema &, const void *wire, size_t size, void *value);
// Project schema file, not executable code. Loader owns all descriptor storage.
struct SchemaFile;
// Caller may choose tighter resource budgets; existing standalone defaults
// remain the engine's upper bounds. The source is copied, never borrowed.
struct SchemaFileLimits {
    size_t source_bytes=1024u*1024u,default_bytes=16u*1024u*1024u;
    uint32_t max_components=UINT32_MAX,max_fields=UINT32_MAX;
    uint32_t max_requirements{}; // Explicit opt-in; legacy descriptor-only consumers reject edges.
};
bool schema_file_limits_valid(const SchemaFileLimits &);
SchemaFile *schema_file_decode(const void *source,size_t bytes,const SchemaFileLimits &,char *error,size_t error_capacity);
SchemaFile *schema_file_load(const char *path, char *error, size_t error_capacity);
void schema_file_destroy(SchemaFile *); // only caller-owned load/decode result; not an AssetServer lease
const Schema *schema_file_data(const SchemaFile *, uint32_t *count);
// Insertion-time ECS dependency, distinct from Schema.required (editor
// removal policy). Both names borrow the original immutable SchemaFile.
struct SchemaRequirement {const char *component,*required;};
const SchemaRequirement *schema_file_requirements(const SchemaFile *,uint32_t *count);
} // namespace veingine::schema
