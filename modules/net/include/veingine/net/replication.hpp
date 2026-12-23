#pragma once
#include "veingine/ecs/types.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::net {
// Stable externally assigned identity, not a local entity index/generation.
struct NetworkIdentity {
    uint64_t id;
};
ecs::EcsStatus net_register_identity(ecs::EcsWorld *, ecs::EcsComponent *);
// The network projection uses the same component bindings as ECSDB. Wire
// indices are derived from sorted stable schema keys, never assigned manually.
struct ReplicationConfig {
    uint32_t max_entities, max_patches;
    size_t max_packet_bytes, max_decoded_bytes;
};
enum ReplicaStatus { REPLICA_OK, REPLICA_INVALID, REPLICA_LIMIT, REPLICA_STALE, REPLICA_UNKNOWN };
struct Replicator;
struct ReplicaStats {
    size_t allocated_bytes;
    uint32_t last_entities, last_patches;
    uint64_t last_sequence;
};
// Selected schemas may arrive in any order; component IDs differ per world.
// Copies bindings, borrows immutable schemas. One receiver per authoritative stream.
Replicator *replica_create(ecs::EcsWorld *, ecs::EcsComponent identity, const schema::ComponentBinding *, uint32_t field_count,
                           ReplicationConfig);
void replica_destroy(Replicator *);
ReplicaStats replica_stats(const Replicator *);
// Per-peer interest/visibility policy, evaluated before any entity IDs or
// component data are written. Null callback explicitly selects all entities.
// Pure trusted callback; may read authoritative policy data, not mutate ECS.
struct ReplicaFilter {bool (*visible)(uint64_t identity,ecs::EcsEntity,void *user){};void *user{};};
// Full state of selected fields on allowed NetworkIdentity entities; caller supplies nonzero sequence.
ReplicaStatus replica_encode(Replicator *, uint64_t sequence, void *packet, size_t capacity, size_t *written,ReplicaFilter filter={});
// Apply only to already-authorized/mapped ECS entities/components. No remote
// structural edits; validate and decode entire packet before any mutation.
ReplicaStatus replica_apply(Replicator *, const void *packet, size_t size);
// Encodes into the replicator's bounded packet buffer. View borrowed until next encode_view.
// Both outputs are cleared on failure when supplied.
ReplicaStatus replica_encode_view(Replicator *, uint64_t sequence, const void **packet, size_t *written,ReplicaFilter filter={});
} // namespace veingine::net
