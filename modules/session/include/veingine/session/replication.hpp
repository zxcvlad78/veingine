#pragma once
#include "veingine/net/replication.hpp"
#include "veingine/session/client.hpp"
#include "veingine/session/server.hpp"
namespace veingine::session {
// Server sends to an authorized peer; receiver pins the transport generation
// of the authenticated/selected authority at connect, not any matching channel.
// This is transport identity, not cryptographic or game-account authentication.
// Session transport
// depends on net, not the other way around.
net::NetResult replica_send_server(net::Replicator *, NetServer *, NetPeerId, uint16_t channel, uint16_t type,
                                   uint64_t sequence,net::ReplicaFilter filter={});
net::ReplicaStatus replica_receive(net::Replicator *, const NetSessionEvent &, NetPeerId authority,
                                   uint16_t channel,uint16_t type);
} // namespace veingine::session
