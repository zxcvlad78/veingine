#pragma once

#include "veingine/session/types.hpp"

namespace veingine::rpc {

struct RpcCallId { uint64_t value{}; };
struct RpcMethodId { uint32_t value{}; };

enum RpcStatus : uint32_t {
    rpc_success, rpc_method_not_found, rpc_application_error, rpc_busy, rpc_timed_out
};

enum RpcEventKind : uint8_t {
    rpc_none, rpc_session_event, rpc_request, rpc_response, rpc_timeout,
    rpc_cancelled, rpc_disconnected, rpc_unknown_method, rpc_overloaded,
    rpc_invalid_wire, rpc_orphan_response, rpc_denied
};

struct RpcEvent {
    RpcEventKind kind = rpc_none;
    session::NetPeerId peer{};
    RpcCallId call{};
    RpcMethodId method{};
    RpcStatus status = rpc_success;
    bool incoming{};
    const uint8_t* data{};
    size_t size{};
    net::NetResult transport{};
    session::NetSessionEvent session{};
};

struct RpcConfig {
    uint16_t channel;
    uint32_t max_calls; // separately bounded inbound and outbound counts
    size_t max_payload;
    uint64_t incoming_timeout_ms;
    const RpcMethodId* methods; // immutable, strictly increasing nonzero IDs; caller owns until rpc_close
    size_t method_count;
};

} // namespace veingine::rpc
