#pragma once

#include "veingine/rpc/types.hpp"
#include "veingine/session/server.hpp"
#include "veingine/session/client.hpp"

namespace veingine::rpc {

struct RpcSlot;
struct RpcRemote;

// Owns bounded allocations and exclusively borrows one session's poll ownership.
// Pump through rpc_poll; raw session polling and additional wrappers are rejected.
// No copying or concurrent access. Session object storage must outlive RPC.
// Close RPC before reopening a closed transport or discarding session storage.
struct Rpc {
    session::NetServer* server{};
    session::NetClient* client{};
    RpcConfig config{};
    RpcSlot* outgoing{};
    RpcSlot* incoming{};
    RpcRemote* remotes{};
    uint8_t* scratch{};
    uint32_t remote_count{};
    uint32_t outgoing_count{}, incoming_count{};
    bool authorizing{}; // typed authorization callback may inspect, not mutate, this endpoint
    uint64_t next_call{};
    uint64_t client_transport_generation{}; // includes a connection before handshake completes
};

// Bind before handshake completes. Session must be open; RPC does not open sockets itself.
net::NetResult rpc_open(Rpc* rpc, session::NetServer* server, RpcConfig config);
net::NetResult rpc_open(Rpc* rpc, session::NetClient* client, RpcConfig config);
void rpc_close(Rpc* rpc);
// Cold erasure of the endpoint-owned encoded scratch after sensitive calls.
void rpc_clear_scratch(Rpc* rpc);
// A direct local transport close surfaces disconnected session events followed by pending call events.
net::NetResult rpc_poll(Rpc* rpc, uint64_t now_ms, RpcEvent* event);
net::NetResult rpc_call(Rpc* rpc, session::NetPeerId peer, RpcMethodId method, const void* data, size_t size,
                   uint64_t now_ms, uint64_t timeout_ms, RpcCallId* call);
net::NetResult rpc_reply(Rpc* rpc, session::NetPeerId peer, RpcCallId call, RpcStatus status,
                    const void* data, size_t size);
// On backpressure the call remains pending; retry after polling.
net::NetResult rpc_cancel(Rpc* rpc, session::NetPeerId peer, RpcCallId call);
size_t rpc_pending(const Rpc* rpc, bool incoming);

} // namespace veingine::rpc
