#pragma once

#include "veingine/session/types.hpp"

namespace veingine::session {

struct NetServer {
    net::NetSocket listener{};
    NetSession *slots{};
    uint32_t capacity{};
    uint32_t cursor{};
    uint32_t pending_admissions{};
    NetSessionConfig config{};
    bool stopping{};
    bool admission_delayed{};
    uint64_t admission_retry_started_ms{};
    net::NetResult pending_accept_error{};
    const void *poll_owner{}; // exclusive higher-level poll token, null for raw session polling
};

net::NetResult net_server_open(NetServer *server, const net::NetAddress *local, int backlog, uint32_t max_peers,
                          NetSessionConfig config);
void net_server_close(NetServer *server);
// Established sessions are pumped even if new admission fails. Retryable
// accept/resource errors emit a non-peer net_session_accept_deferred event
// with the original result, then admission pauses for accept_retry_ms.
// Established events take priority. Actual listener/configuration failures
// still return an error when no established event is available.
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
// Releases one pending reservation after the higher layer has independently
// authorized this exact active peer generation. Does not grant gameplay rights.
net::NetResult net_server_admit(NetServer *,NetPeerId);

} // namespace veingine::session
