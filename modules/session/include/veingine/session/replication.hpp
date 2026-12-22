#pragma once
#include "veingine/net/replication.hpp"
#include "veingine/session/client.hpp"
#include "veingine/session/server.hpp"
namespace veingine::session {
// Caller authorizes direction/peer and chooses channel/type. Session transport
// depends on net, not the other way around.
net::NetResult replica_send_server(net::Replicator *, NetServer *, NetPeerId, uint16_t channel, uint16_t type,
                                   uint64_t sequence);
net::ReplicaStatus replica_receive(net::Replicator *, const NetSessionEvent &, uint16_t channel,
                                   uint16_t type);
} // namespace veingine::session
