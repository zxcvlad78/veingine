#pragma once
#include "remote_service.hpp"
namespace veingine::examples::veinbash::remote {
// Presentation-only state per currently projected mobile entity. No invisible
// history, no authoritative velocity, no future foreign extrapolation.
struct MotionTrack {
    scene::Vec3 displayed{},offset{},target{};
    uint64_t ordinal{},sequence{},started{},last_sample{};
    bool initialized{},owned{};
};
// Advance the bounded presentation correction using one already-authorized
// snapshot/owned-preview target. No velocity or future position is inferred.
bool motion_track_sample(MotionTrack &,scene::Vec3 target,bool owned,uint64_t ordinal,uint64_t sequence,
                         uint64_t now_ms,uint64_t interpolation_ms,scene::Vec3 *);
bool motion_present(MotionTrack &,const server::RemoteClient *,uint64_t actor,float speed,uint64_t now_ms,scene::Transform *);
bool motion_present(MotionTrack &,const server::RemoteService *,uint64_t actor,float speed,uint64_t now_ms,scene::Transform *);
}
