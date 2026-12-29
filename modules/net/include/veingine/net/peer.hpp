#pragma once

#include "veingine/net/socket.hpp"
#include "veingine/net/tls.hpp"

namespace veingine::net {

inline constexpr size_t net_frame_header_size = 8;

// Network order frame: u32 payload length, u16 channel, u16 message type, payload.
// A peer owns the attached socket and bounded frame buffers. Optional TLS
// also owns provider state and bounded ciphertext rings. Do not copy it.
struct NetPeerConfig {
    size_t max_payload;
    size_t tx_capacity;
};

// Shared native buffer range/budget check. Higher protocol layers may
// impose their own minimum sizes without duplicating transport limits.
bool net_peer_config_valid(NetPeerConfig);

struct NetMessage {
    uint16_t channel;
    uint16_t type;
    const uint8_t *data;
    size_t size;
};

struct NetTlsStream;
struct NetPeer {
    NetSocket socket{};
    NetTlsStream *tls{};
    uint8_t *rx{};
    uint8_t *tx{};
    size_t max_payload{};
    size_t tx_capacity{};
    size_t rx_count{};
    size_t rx_target{};
    size_t rx_published_size{}; // bytes in last borrowed frame, for cold sensitive erasure
    size_t tx_head{};
    size_t tx_count{};
    NetStatus terminal = net_ok;
    int error{};
};

// Transfers ownership of a nonblocking, non-listening TCP socket only on success; enables close-on-exec.
// The connection may be established or pending; finish TCP connect before
// a direct secure peer handshake. Secure peers retain the TLS context.
// A zero-initialized peer can be reused after close.
NetResult net_peer_attach(NetPeer *peer, NetSocket *socket, NetPeerConfig config,NetSecurity security={});
void net_peer_close(NetPeer *peer);
// After a sensitive message has been consumed/sent, erase the borrowed last
// frame and only free TX ring space (never queued bytes). Invalidates the
// previous receive view. TLS teardown also erases its owned frame buffers.
void net_peer_clear_unused(NetPeer *peer);
// The framed stream remains unavailable until an explicit TLS handshake completes.
NetResult net_peer_handshake(NetPeer *peer);
NetResult net_peer_shutdown_write(NetPeer *peer);
// Closing only: consume/discard preceding bytes until peer close. TLS requires
// authenticated close_notify; raw EOF is a protocol failure.
NetResult net_peer_drain(NetPeer *peer);
NetResult net_peer_queue(NetPeer *peer, uint16_t channel, uint16_t type, const void *data, size_t size);
NetResult net_peer_flush(NetPeer *peer);
// One message per call. Clears the output on failure. Data view remains valid until next receive or close.
NetResult net_peer_receive(NetPeer *peer, NetMessage *message);

} // namespace veingine::net
