#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>

namespace veingine {

enum NetStatus : uint8_t {
    net_ok, net_would_block, net_closed, net_backpressure,
    net_invalid, net_protocol_error, net_system_error, net_truncated
};

struct NetResult {
    NetStatus status;
    size_t bytes;
    int error;
};

struct NetAddress {
    sockaddr_storage storage{};
    socklen_t size{};
};

struct NetSocket {
    int fd = -1;
};

enum NetEvents : unsigned {
    net_readable = 1u, net_writable = 2u, net_hangup = 4u, net_error = 8u
};

NetResult net_address(NetAddress* out, const char* ip, uint16_t port);
uint16_t net_port(const NetAddress* address);
NetResult net_local_address(NetSocket socket, NetAddress* out);
void net_close(NetSocket* socket);
NetResult net_udp_open(NetSocket* out, const NetAddress* local);
NetResult net_udp_send(NetSocket socket, const NetAddress* destination, const void* data, size_t size);
NetResult net_udp_receive(NetSocket socket, NetAddress* source, void* data, size_t capacity);
NetResult net_tcp_listen(NetSocket* out, const NetAddress* local, int backlog);
NetResult net_tcp_connect(NetSocket* out, const NetAddress* remote);
NetResult net_tcp_finish_connect(NetSocket socket);
NetResult net_tcp_accept(NetSocket listener, NetSocket* out, NetAddress* remote);
NetResult net_tcp_send(NetSocket socket, const void* data, size_t size);
NetResult net_tcp_receive(NetSocket socket, void* data, size_t capacity);
NetResult net_poll(NetSocket socket, unsigned interests, int timeout_ms, unsigned* events);

// Network order frame: u32 payload length, u16 channel, u16 message type, payload.
// A peer owns the attached socket and two bounded allocations. Do not copy it.
struct NetPeerConfig {
    size_t max_payload;
    size_t tx_capacity;
};

struct NetMessage {
    uint16_t channel;
    uint16_t type;
    const uint8_t* data;
    size_t size;
};

struct NetPeer {
    NetSocket socket{};
    uint8_t* rx{};
    uint8_t* tx{};
    size_t max_payload{};
    size_t tx_capacity{};
    size_t rx_count{};
    size_t rx_target{};
    size_t tx_head{};
    size_t tx_count{};
    NetStatus terminal = net_ok;
    int error{};
};

// Transfers socket ownership only on success. A zero-initialized peer can be reused after close.
NetResult net_peer_attach(NetPeer* peer, NetSocket* socket, NetPeerConfig config);
void net_peer_close(NetPeer* peer);
NetResult net_peer_queue(NetPeer* peer, uint16_t channel, uint16_t type, const void* data, size_t size);
NetResult net_peer_flush(NetPeer* peer);
// One message per call. Data view remains valid until next receive or close.
NetResult net_peer_receive(NetPeer* peer, NetMessage* message);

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
    net_session_none, net_session_connected, net_session_message,
    net_session_disconnected, net_session_version_mismatch,
    net_session_timeout, net_session_fault
};

struct NetSessionEvent {
    NetSessionEventKind kind = net_session_none;
    NetPeerId peer{};
    NetMessage message{};
    NetResult result{};
};

enum NetSessionState : uint8_t {
    net_session_empty, net_session_connecting, net_session_wait_hello,
    net_session_wait_welcome, net_session_active, net_session_closing,
    net_session_rejecting
};

// Ownership is explicit. No concurrent access to these structures.
struct NetSession {
    NetPeer peer{};
    NetSessionState state = net_session_empty;
    uint64_t started_ms{};
    uint64_t generation{};
    bool write_shutdown{};
    bool read_shutdown{};
};

struct NetServer {
    NetSocket listener{};
    NetSession* slots{};
    uint32_t capacity{};
    uint32_t cursor{};
    NetSessionConfig config{};
    bool stopping{};
};

struct NetClient {
    NetSession session{};
    NetSessionConfig config{};
};

NetResult net_server_open(NetServer* server, const NetAddress* local, int backlog,
                          uint32_t max_peers, NetSessionConfig config);
void net_server_close(NetServer* server);
NetResult net_server_poll(NetServer* server, uint64_t now_ms, NetSessionEvent* event);
NetResult net_server_send(NetServer* server, NetPeerId peer, uint16_t channel,
                          uint16_t type, const void* data, size_t size);
// Broadcast is atomic with respect to queue capacity: either all active peers enqueue or none.
NetResult net_server_broadcast(NetServer* server, uint16_t channel, uint16_t type,
                               const void* data, size_t size);
NetResult net_server_disconnect(NetServer* server, NetPeerId peer, uint64_t now_ms);
// Stops accepting; drains each established peer. Retry on backpressure after polling.
NetResult net_server_shutdown(NetServer* server, uint64_t now_ms);
size_t net_server_peer_count(const NetServer* server);
NetResult net_client_open(NetClient* client, const NetAddress* remote,
                          NetSessionConfig config, uint64_t now_ms);
void net_client_close(NetClient* client);
NetResult net_client_poll(NetClient* client, uint64_t now_ms, NetSessionEvent* event);
NetResult net_client_send(NetClient* client, uint16_t channel, uint16_t type,
                          const void* data, size_t size);
NetResult net_client_disconnect(NetClient* client, uint64_t now_ms);

} // namespace veingine
