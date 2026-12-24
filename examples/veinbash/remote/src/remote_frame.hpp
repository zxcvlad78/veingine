#pragma once
#include "remote_client.hpp"
namespace veingine::examples::veinbash::server::detail {
// Read publication only. All decoder/draft/candidate pointers stay null.
// Scratch capacity follows observed contents within negotiated limits.
struct RemoteFrame {
    Projection view{};
    RemoteReadStatus status{};
    RemoteReplay replay{};
    uint64_t revision{};
    uint32_t deposit_capacity{},fog_capacity{};
};
bool frame_copy_projection(RemoteFrame &,const Projection *,size_t *copied);
void frame_destroy(RemoteFrame &);
size_t frame_reserved(const RemoteFrame &);
}
