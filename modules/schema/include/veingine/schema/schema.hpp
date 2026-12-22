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
};
struct Schema {
    const char *key;
    const char *label;
    const Property *properties;
    const void *initial; // Full caller-owned POD value, or zero. Borrowed.
    ecs::EcsComponentDesc storage;
    uint32_t property_count;
    bool required; // Structural authored component: cannot be removed.
};
// Descriptor validation rejects malformed/overlapping/out-of-bounds fields
// and invalid reflected defaults (finite scalar, boolean and UTF-8 text).
bool schema_valid(const Schema &);
bool property_format(const Property &, const void *component, char *out, size_t capacity);
bool property_parse(const Property &, void *component, const char *text);
// Project schema file, not executable code. Loader owns all descriptor storage.
struct SchemaFile;
SchemaFile *schema_file_load(const char *path, char *error, size_t error_capacity);
void schema_file_destroy(SchemaFile *);
const Schema *schema_file_data(const SchemaFile *, uint32_t *count);
} // namespace veingine::schema
