#pragma once

#include "veingine/net/peer.hpp"

namespace veingine::session {

// Session protocol reserves channel zero; all application messages use nonzero channels.
// All time values are caller-provided monotonic milliseconds, independent of wall clock.
struct NetSessionConfig {
    net::NetPeerConfig buffers;
    uint32_t version;
    uint64_t handshake_timeout_ms;
    uint64_t close_timeout_ms;
    // Server-only delay after a retryable admission/resource fault (not normal EAGAIN).
    uint64_t accept_retry_ms{50};
    net::NetSecurity security{}; // explicit plaintext or verified TLS context
    uint32_t pending_admission_limit{}; // server-only opt-in cap, zero disables
};

// Process-local non-repeating transport identity; slot locates storage, generation validates ownership.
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
    net_session_fault,
    net_session_accept_deferred // server-only diagnostic; no peer identity
};

struct NetSessionEvent {
    NetSessionEventKind kind = net_session_none;
    NetPeerId peer{};
    net::NetMessage message{};
    net::NetResult result{};
};

enum NetSessionState : uint8_t {
    net_session_empty,
    net_session_connecting,
    net_session_wait_hello,
    net_session_wait_welcome,
    net_session_active,
    net_session_closing,
    net_session_rejecting,
    net_session_tls_client,
    net_session_tls_server
};

// Ownership is explicit. No concurrent access to these structures.
struct NetSession {
    net::NetPeer peer{};
    NetSessionState state = net_session_empty;
    uint64_t started_ms{};
    uint64_t generation{};
    bool admitted{}; // server reservation released only by explicit higher-level admission
    bool disconnect_pending{};
    bool write_shutdown{};
    bool read_shutdown{};
};

} // namespace veingine::session
