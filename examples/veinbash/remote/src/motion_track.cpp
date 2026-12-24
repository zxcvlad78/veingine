#include "motion_track.hpp"
namespace veingine::examples::veinbash::remote {
namespace {
scene::Vec3 corrected(const MotionTrack &t,scene::Vec3 target,uint64_t now,uint64_t duration){
    const uint64_t elapsed=now-t.started;
    if(!duration||elapsed>=duration)return target;
    if(!elapsed)return t.displayed; // exact start, no subtract/add roundtrip
    const float weight=float(double(duration-elapsed)/double(duration));
    return {target.x+t.offset.x*weight,target.y+t.offset.y*weight,target.z+t.offset.z*weight};
}
}
bool motion_track_sample(MotionTrack &t,scene::Vec3 target,bool owned,uint64_t ordinal,uint64_t sequence,
                         uint64_t now,uint64_t duration,scene::Vec3 *out){
    if(!out||!ordinal)return false;
    if(!t.initialized||t.owned!=owned||now<t.last_sample||ordinal<t.ordinal){
        // New visible identity, authority ownership change or invalid sample
        // timeline cannot inherit previous rendered movement.
        t={};t.initialized=true;t.owned=owned;t.displayed=t.target=target;
        t.ordinal=ordinal;t.sequence=sequence;t.started=t.last_sample=now;*out=target;return true;
    }
    if(t.ordinal!=ordinal||t.sequence!=sequence){
        // Before retargeting, evaluate the previous bounded correction at the
        // actual current time. At low FPS the previous target may already be
        // reached even though no intermediate frame was drawn. Restarting
        // from the last drawn pose each ordinal would freeze such movement.
        if(t.target.x!=target.x||t.target.y!=target.y||t.target.z!=target.z){
            t.displayed=corrected(t,t.target,now,duration);
            t.offset={t.displayed.x-target.x,t.displayed.y-target.y,t.displayed.z-target.z};
            t.started=now;
        }
        // An unchanged authoritative position must not restart correction.
        t.ordinal=ordinal;t.sequence=sequence;
    }
    t.target=target;t.displayed=corrected(t,target,now,duration);t.last_sample=now;*out=t.displayed;return true;
}
template<class Client>bool motion_present_owner(MotionTrack &t,const Client *remote,uint64_t actor,float speed,uint64_t now,scene::Transform *out){
    const auto *p=server::remote_projection(remote);
    const auto *row=p?server::projection_find(*p,actor):nullptr;
    uint64_t sequence{};
    if(!row||!out||!server::remote_preview(remote,actor,speed,now,out,&sequence))return false;
    if(!row->movable){t={};return true;}
    return motion_track_sample(t,out->translation,row->owned,p->ordinal,sequence,now,server::remote_interpolation_ms(remote),&out->translation);
}
bool motion_present(MotionTrack &t,const server::RemoteClient *r,uint64_t actor,float speed,uint64_t now,scene::Transform *out){return motion_present_owner(t,r,actor,speed,now,out);}
bool motion_present(MotionTrack &t,const server::RemoteService *r,uint64_t actor,float speed,uint64_t now,scene::Transform *out){return motion_present_owner(t,r,actor,speed,now,out);}
}
