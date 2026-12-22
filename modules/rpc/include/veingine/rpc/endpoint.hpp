#pragma once

#include "veingine/rpc/types.hpp"
#include "veingine/session/server.hpp"
#include "veingine/session/client.hpp"

namespace veingine::rpc {

struct RpcSlot;
struct RpcRemote;

// Owns bounded allocations, borrows a session. Pump through rpc_poll, not session_poll.
// No copying or concurrent access. Close before destroying the session.
struct Rpc {
    session::NetServer* server{};
    session::NetClient* client{};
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
net::NetResult rpc_open(Rpc* rpc, session::NetServer* server, RpcConfig config);
net::NetResult rpc_open(Rpc* rpc, session::NetClient* client, RpcConfig config);
void rpc_close(Rpc* rpc);
net::NetResult rpc_poll(Rpc* rpc, uint64_t now_ms, RpcEvent* event);
net::NetResult rpc_call(Rpc* rpc, session::NetPeerId peer, RpcMethodId method, const void* data, size_t size,
                   uint64_t now_ms, uint64_t timeout_ms, RpcCallId* call);
net::NetResult rpc_reply(Rpc* rpc, session::NetPeerId peer, RpcCallId call, RpcStatus status,
                    const void* data, size_t size);
// On backpressure the call remains pending; retry after polling.
net::NetResult rpc_cancel(Rpc* rpc, session::NetPeerId peer, RpcCallId call);
size_t rpc_pending(const Rpc* rpc, bool incoming);

} // namespace veingine::rpc
