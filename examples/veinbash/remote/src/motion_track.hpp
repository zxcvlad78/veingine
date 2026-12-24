#pragma once
#include "remote_client.hpp"
namespace veingine::examples::veinbash::remote {
// Presentation-only state per currently projected mobile entity. No invisible
// history, no authoritative velocity, no future foreign extrapolation.
struct MotionTrack {
    scene::Vec3 displayed{},offset{},target{};
    uint64_t ordinal{},sequence{},started{},last_sample{};
    bool initialized{},owned{};
};
bool motion_present(MotionTrack &,const server::RemoteClient *,uint64_t actor,float speed,uint64_t now_ms,scene::Transform *);
}
