#include "action_track.hpp"
namespace veingine::examples::veinbash::remote {
namespace {
float phase_at(const ActionTrack &t,uint64_t now,uint64_t duration){
    const auto elapsed=now-t.started;
    if(!duration||elapsed>=duration)return t.target.phase;
    return t.from+(t.target.phase-t.from)*float(double(elapsed)/duration);
}
}
bool action_present(ActionTrack &t,const ActorActionSample &sample,uint64_t ordinal,uint64_t now,uint64_t duration,ActorActionSample *out){
    if(!out||!ordinal||!actor_action_sample_valid(sample))return false;
    if(!t.initialized||now<t.last_sample||ordinal<t.ordinal){
        t={};t.initialized=true;t.target=t.displayed=sample;t.from=sample.phase;t.started=now;t.ordinal=ordinal;
    }else if(ordinal!=t.ordinal){
        const bool same=sample.kind==t.target.kind&&sample.tool==t.target.tool&&sample.flags==t.target.flags;
        // A commit, reset, interrupted action or changed clip snaps to the
        // latest actual sample; never interpolate backwards through impact.
        // Preserve the elapsed progress of the old interval even if there
        // was no intermediate render before this fresh authority sample.
        const float previous=phase_at(t,now,duration);
        t.from=same&&!(sample.flags&ACTOR_ACTION_COMMITTED)&&sample.phase>=previous?previous:sample.phase;
        t.target=sample;t.started=now;t.ordinal=ordinal;
    }
    t.displayed=t.target;
    t.displayed.phase=phase_at(t,now,duration);
    t.last_sample=now;*out=t.displayed;return true;
}
}
