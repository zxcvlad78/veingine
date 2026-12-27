#pragma once
#include "veingine/rpc/endpoint.hpp"

namespace veingine::rpc::detail {
// Transitions apply only to the exact live (peer generation, call, method).
bool rpc_admit_typed(Rpc *,session::NetPeerId,RpcCallId,RpcMethodId);
net::NetResult rpc_reject_typed(Rpc *,session::NetPeerId,RpcCallId,RpcMethodId);
net::NetResult rpc_reply_typed(Rpc *,session::NetPeerId,RpcCallId,RpcMethodId,RpcStatus,const void *,size_t);
}
