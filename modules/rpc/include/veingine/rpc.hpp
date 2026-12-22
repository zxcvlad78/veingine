#pragma once

#include "veingine/session.hpp"

namespace veingine {

struct RpcCallId { uint64_t value{}; };
struct RpcMethodId { uint32_t value{}; };

enum RpcStatus : uint32_t {
    rpc_success, rpc_method_not_found, rpc_application_error, rpc_busy, rpc_timed_out
};

enum RpcEventKind : uint8_t {
    rpc_none, rpc_session_event, rpc_request, rpc_response, rpc_timeout,
    rpc_cancelled, rpc_disconnected, rpc_unknown_method, rpc_overloaded,
    rpc_invalid_wire, rpc_orphan_response
};

struct RpcEvent {
    RpcEventKind kind = rpc_none;
    NetPeerId peer{};
    RpcCallId call{};
    RpcMethodId method{};
    RpcStatus status = rpc_success;
    bool incoming{};
    const uint8_t* data{};
    size_t size{};
    NetResult transport{};
    NetSessionEvent session{};
};

struct RpcConfig {
    uint16_t channel;
    uint32_t max_calls; // separately bounded inbound and outbound counts
    size_t max_payload;
    uint64_t incoming_timeout_ms;
    const RpcMethodId* methods; // immutable, strictly increasing nonzero IDs; caller owns until rpc_close
    size_t method_count;
};

struct RpcSlot;
struct RpcRemote;

// Owns bounded allocations, borrows a session. Pump through rpc_poll, not session_poll.
// No copying or concurrent access. Close before destroying the session.
struct Rpc {
    NetServer* server{};
    NetClient* client{};
    RpcConfig config{};
    RpcSlot* outgoing{};
    RpcSlot* incoming{};
    RpcRemote* remotes{};
    uint8_t* scratch{};
    uint32_t remote_count{};
    uint64_t next_call{};
    uint64_t client_generation{};
};

// Bind before handshake completes. Session must be open; RPC does not open sockets itself.
NetResult rpc_open(Rpc* rpc, NetServer* server, RpcConfig config);
NetResult rpc_open(Rpc* rpc, NetClient* client, RpcConfig config);
void rpc_close(Rpc* rpc);
NetResult rpc_poll(Rpc* rpc, uint64_t now_ms, RpcEvent* event);
NetResult rpc_call(Rpc* rpc, NetPeerId peer, RpcMethodId method, const void* data, size_t size,
                   uint64_t now_ms, uint64_t timeout_ms, RpcCallId* call);
NetResult rpc_reply(Rpc* rpc, NetPeerId peer, RpcCallId call, RpcStatus status,
                    const void* data, size_t size);
// On backpressure the call remains pending; retry after polling.
NetResult rpc_cancel(Rpc* rpc, NetPeerId peer, RpcCallId call);
size_t rpc_pending(const Rpc* rpc, bool incoming);

} // namespace veingine
