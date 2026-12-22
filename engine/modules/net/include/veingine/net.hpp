#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>

namespace veingine {

enum NetStatus : uint8_t {
    net_ok,
    net_would_block,
    net_closed,
    net_backpressure,
    net_invalid,
    net_protocol_error,
    net_system_error,
    net_truncated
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

enum NetEvents : unsigned { net_readable = 1u, net_writable = 2u, net_hangup = 4u, net_error = 8u };

NetResult net_address(NetAddress *out, const char *ip, uint16_t port);
uint16_t net_port(const NetAddress *address);
NetResult net_local_address(NetSocket socket, NetAddress *out);
void net_close(NetSocket *socket);
NetResult net_udp_open(NetSocket *out, const NetAddress *local);
NetResult net_udp_send(NetSocket socket, const NetAddress *destination, const void *data, size_t size);
NetResult net_udp_receive(NetSocket socket, NetAddress *source, void *data, size_t capacity);
NetResult net_tcp_listen(NetSocket *out, const NetAddress *local, int backlog);
NetResult net_tcp_connect(NetSocket *out, const NetAddress *remote);
NetResult net_tcp_finish_connect(NetSocket socket);
NetResult net_tcp_accept(NetSocket listener, NetSocket *out, NetAddress *remote);
NetResult net_tcp_send(NetSocket socket, const void *data, size_t size);
NetResult net_tcp_shutdown_write(NetSocket socket);
NetResult net_tcp_receive(NetSocket socket, void *data, size_t capacity);
NetResult net_poll(NetSocket socket, unsigned interests, int timeout_ms, unsigned *events);

inline constexpr size_t net_frame_header_size = 8;

// Network order frame: u32 payload length, u16 channel, u16 message type, payload.
// A peer owns the attached socket and two bounded allocations. Do not copy it.
struct NetPeerConfig {
    size_t max_payload;
    size_t tx_capacity;
};

struct NetMessage {
    uint16_t channel;
    uint16_t type;
    const uint8_t *data;
    size_t size;
};

struct NetPeer {
    NetSocket socket{};
    uint8_t *rx{};
    uint8_t *tx{};
    size_t max_payload{};
    size_t tx_capacity{};
    size_t rx_count{};
    size_t rx_target{};
    size_t tx_head{};
    size_t tx_count{};
    NetStatus terminal = net_ok;
    int error{};
};

// Transfers ownership of a nonblocking, non-listening TCP socket only on success.
// The connection must be established or pending. A zero-initialized peer can be reused after close.
NetResult net_peer_attach(NetPeer *peer, NetSocket *socket, NetPeerConfig config);
void net_peer_close(NetPeer *peer);
NetResult net_peer_queue(NetPeer *peer, uint16_t channel, uint16_t type, const void *data, size_t size);
NetResult net_peer_flush(NetPeer *peer);
// One message per call. Data view remains valid until next receive or close.
NetResult net_peer_receive(NetPeer *peer, NetMessage *message);

} // namespace veingine
