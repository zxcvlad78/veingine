#pragma once
#include "protocol.hpp"
#include "projection_chunk.hpp"
namespace veingine::examples::veinbash::server {
// One outstanding pull per caller-side connection. Incomplete/malformed chunks
// never reach the logical decoder. Storage grows only after bounded first header.
struct ProjectionInbox {
    rpc::RpcCallId call{};session::NetPeerId peer{};
    ProjectionLimits limits{};ProjectionChunk first{};
    uint8_t *bytes{};size_t capacity{},size{};uint32_t next{};bool faulted{};
};
void projection_inbox_destroy(ProjectionInbox *);
bool projection_inbox_begin(ProjectionInbox *,session::NetPeerId,rpc::RpcCallId,ProjectionLimits={});
bool projection_inbox_frame(ProjectionInbox *,const rpc::TypedEvent &);
enum class ProjectionReceive:uint8_t {committed,rejected,fault};
ProjectionReceive projection_inbox_finish(ProjectionInbox *,Projection *,const rpc::TypedEvent &);
} // namespace veingine::examples::veinbash::server
