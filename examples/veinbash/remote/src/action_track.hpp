#pragma once
#include "simulation/actors/action_sample.hpp"
namespace veingine::examples::veinbash::remote {
// Presentation-only interpolation between already received phases. No
// extrapolation, no speculative work/cargo, no hidden actor history.
struct ActionTrack {
    ActorActionSample target{},displayed{};
    uint64_t ordinal{},started{},last_sample{};
    float from{};
    bool initialized{};
};
bool action_present(ActionTrack &,const ActorActionSample &,uint64_t ordinal,uint64_t now_ms,uint64_t interpolation_ms,ActorActionSample *);
}
