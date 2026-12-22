#pragma once
#include "veingine/ecs/types.hpp"
#include "veingine/session/client.hpp"
#include "veingine/session/server.hpp"
namespace veingine::net_ecs {
// Stable externally assigned identity, not a local entity index/generation.
struct NetworkIdentity {
    uint64_t id;
};
ecs::EcsStatus net_ecs_register(ecs::EcsWorld *, ecs::EcsComponent *);
using Encode = bool (*)(const void *component, uint8_t *wire, size_t wire_size);
using Decode = bool (*)(const uint8_t *wire, size_t wire_size, void *aligned_component);
// Explicit pure codecs; never send native struct memory or pointers.
struct Field {
    uint32_t wire_id;
    ecs::EcsComponent component;
    uint32_t wire_size;
    Encode encode;
    Decode decode;
};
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
// Fields strictly ordered by wire ID; component IDs may differ per world.
// Copies schema. One receiver replicator per authoritative stream.
Replicator *replica_create(ecs::EcsWorld *, ecs::EcsComponent identity, const Field *, uint32_t field_count,
                           ReplicationConfig);
void replica_destroy(Replicator *);
ReplicaStats replica_stats(const Replicator *);
// Full state of selected fields on NetworkIdentity entities; caller supplies nonzero sequence.
ReplicaStatus replica_encode(Replicator *, uint64_t sequence, void *packet, size_t capacity, size_t *written);
// Apply only to already-authorized/mapped ECS entities/components. No remote
// structural edits; validate and decode entire packet before any mutation.
ReplicaStatus replica_apply(Replicator *, const void *packet, size_t size);
// Actual session transport helpers; caller authorizes direction/peer and chooses channel/type.
net::NetResult replica_send_server(Replicator *, session::NetServer *, session::NetPeerId, uint16_t channel,
                                   uint16_t type, uint64_t sequence);
ReplicaStatus replica_receive(Replicator *, const session::NetSessionEvent &, uint16_t channel,
                              uint16_t type);
} // namespace veingine::net_ecs
