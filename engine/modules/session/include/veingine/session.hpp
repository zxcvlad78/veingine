#pragma once
#include "veingine/net.hpp"
namespace veingine {
// Session protocol reserves channel zero; all application messages use nonzero channels.
// All time values are caller-provided monotonic milliseconds, independent of wall clock.
struct NetSessionConfig {
    NetPeerConfig buffers;
    uint32_t version;
    uint64_t handshake_timeout_ms;
    uint64_t close_timeout_ms;
};

struct NetPeerId {
    uint32_t slot{};
    uint64_t generation{};
};

enum NetSessionEventKind : uint8_t {
    net_session_none,
    net_session_connected,
    net_session_message,
    net_session_disconnected,
    net_session_version_mismatch,
    net_session_timeout,
    net_session_fault
};

struct NetSessionEvent {
    NetSessionEventKind kind = net_session_none;
    NetPeerId peer{};
    NetMessage message{};
    NetResult result{};
};

enum NetSessionState : uint8_t {
    net_session_empty,
    net_session_connecting,
    net_session_wait_hello,
    net_session_wait_welcome,
    net_session_active,
    net_session_closing,
    net_session_rejecting
};

// Ownership is explicit. No concurrent access to these structures.
struct NetSession {
    NetPeer peer{};
    NetSessionState state = net_session_empty;
    uint64_t started_ms{};
    uint64_t generation{};
    bool disconnect_pending{};
    bool write_shutdown{};
    bool read_shutdown{};
};

struct NetServer {
    NetSocket listener{};
    NetSession *slots{};
    uint32_t capacity{};
    uint32_t cursor{};
    NetSessionConfig config{};
    bool stopping{};
};

struct NetClient {
    NetSession session{};
    NetSessionConfig config{};
};

NetResult net_server_open(NetServer *server, const NetAddress *local, int backlog, uint32_t max_peers,
                          NetSessionConfig config);
void net_server_close(NetServer *server);
NetResult net_server_poll(NetServer *server, uint64_t now_ms, NetSessionEvent *event);
NetResult net_server_send(NetServer *server, NetPeerId peer, uint16_t channel, uint16_t type,
                          const void *data, size_t size);
// Broadcast is atomic with respect to queue capacity: either all active peers enqueue or none.
NetResult net_server_broadcast(NetServer *server, uint16_t channel, uint16_t type, const void *data,
                               size_t size);
NetResult net_server_disconnect(NetServer *server, NetPeerId peer, uint64_t now_ms);
// Stops accepting immediately and starts a bounded close for each established peer.
// Poll until all peers have disconnected or timed out.
NetResult net_server_shutdown(NetServer *server, uint64_t now_ms);
size_t net_server_peer_count(const NetServer *server);
NetResult net_client_open(NetClient *client, const NetAddress *remote, NetSessionConfig config,
                          uint64_t now_ms);
void net_client_close(NetClient *client);
NetResult net_client_poll(NetClient *client, uint64_t now_ms, NetSessionEvent *event);
NetResult net_client_send(NetClient *client, uint16_t channel, uint16_t type, const void *data, size_t size);
NetResult net_client_disconnect(NetClient *client, uint64_t now_ms);

} // namespace veingine
