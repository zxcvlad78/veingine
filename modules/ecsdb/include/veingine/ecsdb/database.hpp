#pragma once
#include "veingine/schema/registry.hpp"
#include "veingine/ecsdb/diagnostic.hpp"
#include "veingine/ecs/entity.hpp"

namespace veingine::ecsdb {
// Single reflection declaration is borrowed for database lifetime. Binding
// is to an existing native or data-defined ECS component, never duplicate storage.
using Binding = schema::ComponentBinding;
using Database = schema::Registry;
struct Draft;
Database *database_create(ecs::EcsWorld *, const Binding *, uint32_t count, size_t max_scratch_bytes);
// Atomic registration for a new schema bundle with stable named requirements.
// Defaults are taken from the required schema itself (never a second table).
// Schemas are borrowed immutable; dependency names need only survive the call.
using ComponentSpec = schema::ComponentSpec;
Database *database_register(ecs::EcsWorld *,const ComponentSpec *,uint32_t count,size_t max_scratch_bytes);
// Read-only authored catalog need not create an empty temporary ECS world.
Database *database_catalog(const schema::Schema *const *,uint32_t,size_t max_scratch_bytes);
void database_destroy(Database *);
uint32_t database_count(const Database *);
const Binding *database_binding(const Database *, uint32_t index); // sorted by stable schema key
const Binding *database_find(const Database *, const char *key);
// Compatibility check for exact portable field order/type/keys, not a security hash.
uint64_t database_signature(const Database *);
// One caller-owned reusable draft per loading/command thread. Draft storage is reused; no temporary heap allocations
// by the binary codec. Text conversion may allocate locale state. ECS spawn
// handles normal archetype storage allocation.
Draft *draft_create(const Database *);
void draft_destroy(Draft *);
void draft_reset(Draft *);
bool draft_add(Draft *, const char *component,DraftDiagnostic *diagnostic=nullptr);
// Copies a complete, validated trusted native component value. Tags use null.
// The value must have the alignment/size of the registered schema.
bool draft_set_native(Draft *,uint32_t database_index,const void *value);
bool draft_property(Draft *, const char *component, const char *field, const char *value,DraftDiagnostic *diagnostic=nullptr);
// Borrowed aligned authored component value until draft mutation/destruction;
// nullptr means absent. For a tag the nonnull result is only presence, do not read.
const void *draft_value(const Draft *,uint32_t database_index);
const void *draft_value(const Draft *,const char *component);
// Snapshot format is versioned, registry-signature checked, no local IDs/pointers.
// This is an authored entity composition; identity/permissions for remotely
// applied deltas are the responsibility of the networking system.
bool entity_encode(const Database *, ecs::EcsEntity, void *wire, size_t capacity, size_t *written);
bool draft_encode(const Draft *,void *wire,size_t capacity,size_t *written);
bool draft_decode(Draft *, const void *wire, size_t size);
ecs::EcsStatus draft_spawn(Draft *, ecs::EcsEntity *out,DraftDiagnostic *diagnostic=nullptr);
// Owner-thread bulk instantiation of one composition. All or none; output
// unchanged on failure. Native values initialize dense rows during ECS spawn.
ecs::EcsStatus draft_spawn_many(Draft *,uint32_t count,ecs::EcsEntity *out,DraftDiagnostic *diagnostic=nullptr);
// Native-only, world-local runtime components (e.g. owner/asset handles) can
// join the same archetype without polluting the portable schema. They are
// default-initialized by ECS; caller initializes per-instance values. Extras
// must be sorted, unique, and disjoint from explicitly authored components.
// Create the draft after registering all intended native component IDs.
ecs::EcsStatus draft_spawn_many_with(Draft *,ecs::EcsTypes extra,uint32_t count,ecs::EcsEntity *out,DraftDiagnostic *diagnostic=nullptr);
// Reserve the exact same authored + native + implicit composition, without
// populating any entity or consuming a handle. Capacity is absolute.
ecs::EcsStatus draft_reserve_with(Draft *,ecs::EcsTypes extra,uint32_t capacity,DraftDiagnostic *diagnostic=nullptr);
} // namespace veingine::ecsdb
