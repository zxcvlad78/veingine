#pragma once
#include "protocol.hpp"
namespace veingine::examples::veinbash::server {
// One outstanding pull per caller-side connection. Faulted framing requires
// transport close; do not attach late raw frames to another request.
struct ProjectionInbox {
    rpc::RpcCallId call{};
    session::NetPeerId peer{};
    size_t size{};
    bool faulted{};
    uint8_t bytes[projection_wire_limit]{};
};
bool projection_inbox_begin(ProjectionInbox *,session::NetPeerId,rpc::RpcCallId);
bool projection_inbox_frame(ProjectionInbox *,const rpc::TypedEvent &);
enum class ProjectionReceive:uint8_t {committed,rejected,fault};
ProjectionReceive projection_inbox_finish(ProjectionInbox *,Projection *,const rpc::TypedEvent &);
} // namespace veingine::examples::veinbash::server
