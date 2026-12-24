#include "motion_track.hpp"
namespace veingine::examples::veinbash::remote {
bool motion_present(MotionTrack &t,const server::RemoteClient *remote,uint64_t actor,float speed,uint64_t now,scene::Transform *out){
    const auto *p=server::remote_projection(remote);
    const auto *row=p?server::projection_find(*p,actor):nullptr;
    uint64_t sequence{};
    if(!row||!out||!server::remote_preview(remote,actor,speed,now,out,&sequence))return false;
    if(!row->movable){t={};return true;}
    if(!t.initialized||t.owned!=row->owned||now<t.last_sample){
        // New visible identity, authority ownership change or invalid sample
        // timeline cannot inherit previous rendered movement.
        t={};t.initialized=true;t.owned=row->owned;t.displayed=t.target=out->translation;
        t.ordinal=p->ordinal;t.sequence=sequence;t.started=t.last_sample=now;return true;
    }
    if(t.ordinal!=p->ordinal||t.sequence!=sequence){
        // An unchanged authoritative position must not restart correction
        // forever merely because another snapshot ordinal arrived.
        if(t.target.x!=out->translation.x||t.target.y!=out->translation.y||t.target.z!=out->translation.z){
            t.offset={t.displayed.x-out->translation.x,t.displayed.y-out->translation.y,t.displayed.z-out->translation.z};
            t.started=now;
        }
        t.ordinal=p->ordinal;t.sequence=sequence;
    }
    t.target=out->translation;
    const auto duration=server::remote_interpolation_ms(remote);
    const uint64_t elapsed=now-t.started;
    const float weight=duration&&elapsed<duration?float(double(duration-elapsed)/double(duration)):0;
    if(weight==1)out->translation=t.displayed;
    else {out->translation.x+=t.offset.x*weight;out->translation.y+=t.offset.y*weight;out->translation.z+=t.offset.z*weight;}
    t.displayed=out->translation;t.last_sample=now;
    return true;
}
}
