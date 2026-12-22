#pragma once

#include "veingine/session/types.hpp"

namespace veingine::session {

struct NetServer {
    net::NetSocket listener{};
    NetSession *slots{};
    uint32_t capacity{};
    uint32_t cursor{};
    NetSessionConfig config{};
    bool stopping{};
    const void *poll_owner{}; // exclusive higher-level poll token, null for raw session polling
};

net::NetResult net_server_open(NetServer *server, const net::NetAddress *local, int backlog, uint32_t max_peers,
                          NetSessionConfig config);
void net_server_close(NetServer *server);
// Established sessions are pumped even if a new accept/allocation fails.
// A session event takes priority; when no event is available, the accept error is returned.
net::NetResult net_server_poll(NetServer *server, uint64_t now_ms, NetSessionEvent *event,
                               const void *poll_owner = nullptr);
net::NetResult net_server_send(NetServer *server, NetPeerId peer, uint16_t channel, uint16_t type,
                          const void *data, size_t size);
// Broadcast is atomic with respect to queue capacity: either all active peers enqueue or none.
net::NetResult net_server_broadcast(NetServer *server, uint16_t channel, uint16_t type, const void *data,
                               size_t size);
net::NetResult net_server_disconnect(NetServer *server, NetPeerId peer, uint64_t now_ms);
// Stops accepting immediately and starts a bounded close for each established peer.
// Poll until all peers have disconnected or timed out.
net::NetResult net_server_shutdown(NetServer *server, uint64_t now_ms);
size_t net_server_peer_count(const NetServer *server);

} // namespace veingine::session
