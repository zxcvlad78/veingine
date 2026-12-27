#pragma once
#include "veingine/schema/schema.hpp"
namespace veingine::schema {
// Immutable schema projection, optionally bound to a concrete ECS world.
// This is the one registry used by ECSDB drafts, net and other consumers.
// Schema descriptors/keys/defaults are borrowed for the registry lifetime.
struct Registry;
struct RegistryEntry {ComponentBinding binding;size_t native_offset,wire_size;};
struct ComponentSpec {const Schema *schema;const char *const *required;uint32_t required_count;};
Registry *registry_catalog(const Schema *const *,uint32_t count,size_t max_native_bytes);
Registry *registry_bind(ecs::EcsWorld *,const ComponentBinding *,uint32_t count,size_t max_native_bytes);
// Atomic register bundle; names refer to schemas within this bundle.
Registry *registry_register(ecs::EcsWorld *,const ComponentSpec *,uint32_t count,size_t max_native_bytes);
void registry_destroy(Registry *);
uint32_t registry_count(const Registry *);
const RegistryEntry *registry_entry(const Registry *,uint32_t index);
const RegistryEntry *registry_find(const Registry *,const char *key);
const RegistryEntry *registry_find_component(const Registry *,ecs::EcsComponent);
uint32_t registry_index(const Registry *,const RegistryEntry *);
ecs::EcsWorld *registry_world(const Registry *);
size_t registry_native_bytes(const Registry *);
size_t registry_native_alignment(const Registry *);
size_t registry_allocated_bytes(const Registry *);
uint64_t registry_signature(const Registry *);
// The entry was fully validated/size-computed at registry construction. Same
// canonical payload codec, skips repeated structural size scan per instance.
// Entry must be a live borrowed entry, not fabricated or mutated.
bool registry_wire_encode(const RegistryEntry &,const void *value,void *wire,size_t size);
bool registry_wire_decode(const RegistryEntry &,const void *wire,size_t size,void *value);
// Canonical little-endian subset: strictly increasing reflected property
// ordinals, positive count, no padding. Same scalar/text codec as the full
// component. Unselected primitive fields are not read unless the schema has
// a custom validator (then the complete native invariant is checked first).
// The caller supplies live aligned native storage and a nonaliasing wire
// buffer. Failure leaves output unchanged. Size output is unchanged on error.
bool registry_wire_selected_size(const RegistryEntry &,const uint32_t *fields,uint32_t count,size_t *out);
bool registry_wire_selected_encode(const RegistryEntry &,const uint32_t *fields,uint32_t count,
    const void *value,void *wire,size_t size);
// Decode one canonical reflected field to scratch starting at byte zero,
// not at its native component offset. No whole native object is constructed.
// The output scratch must be nonaliasing with wire.
bool registry_wire_field_decode(const RegistryEntry &,uint32_t field,const void *wire,size_t size,
    void *scratch,size_t scratch_capacity);

} // namespace veingine::schema
