#pragma once
#include <stdint.h>
#include <math.h>

namespace veingine::examples::veinbash {
// Contact follows the actual committed work cycle. First cycle winds up
// from neutral to an authored contact marker. Later cycles recover from the
// preceding impact, loop around, and return to the same contact. On the
// commit tick show the contact even when simulation immediately starts travel.
inline double action_pose_progress(double progress,double marker,bool repeated,bool committed){
    if(committed)return marker;
    if(!repeated)return progress*marker;
    const double phase=marker+progress;
    return phase>=1?phase-1:phase;
}
inline double action_pose_phase(uint64_t elapsed,uint64_t period,double marker,bool repeated,bool committed){
    if(committed)return marker;
    if(!period)return 0;
    return action_pose_progress(fmin(1.,double(elapsed)/period),marker,repeated,false);
}
// Finite two-interval native action. The authored visual contact frame can
// differ from the native contact fraction; neither interval loops. An exact
// committed event always displays the authored contact even with float roundoff.
inline bool finite_action_pose_progress(double phase,double native_contact,double marker,bool committed,double *out){
    if(!out||!isfinite(phase)||phase<0||phase>1||!isfinite(native_contact)||native_contact<=0||native_contact>1||
       !isfinite(marker)||marker<=0||marker>1)return false;
    if(committed){*out=marker;return true;}
    *out=phase<=native_contact?marker*phase/native_contact:
        marker+(1-marker)*(phase-native_contact)/(1-native_contact);
    return true;
}
// Count actual marker crossings in the same time interval that advances the
// baked animation clip. Marker 0 is not a new footfall on initial entry.
inline uint32_t walk_contact_crossings(double previous,double advance,double period,const float *markers,uint32_t count){
    if(!markers||!count||!isfinite(previous)||!isfinite(advance)||!isfinite(period)||previous<0||advance<=0||period<=0)return 0;
    const double from=previous/period,to=from+advance/period;
    double hits=0;
    for(uint32_t i=0;i<count;++i){
        if(!isfinite(markers[i])||markers[i]<0||markers[i]>=1)return 0;
        hits+=floor(to-markers[i])-floor(from-markers[i]);
    }
    return hits>=UINT32_MAX?UINT32_MAX:uint32_t(hits);
}
}
