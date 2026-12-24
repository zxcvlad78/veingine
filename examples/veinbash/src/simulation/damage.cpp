#include "simulation/damage.hpp"
#include <math.h>
namespace veingine::examples::veinbash {
namespace {
bool bounded(double v,double cap){return isfinite(v)&&v>=0&&v<=cap;}
// Roundoff can overshoot a mathematical sum bound by one ulp. Clamp each
// nonnegative addition against the remaining capacity before adding, then
// clamp the final representable result; never allow overflow at DBL_MAX.
double bounded_add(double sum,double value,double maximum){return fmin(maximum,sum+fmin(value,maximum-sum));}
}
bool damage_resolve(const DamageCatalog &catalog,uint32_t profile,double magnitude,DamageImpact *out,
                    DamageTransmission transmission,void *context){
    if(!out||!catalog.types||!catalog.profiles||profile>=catalog.profile_count||!isfinite(magnitude)||magnitude<0)return false;
    const auto &p=catalog.profiles[profile];
    if(!p.terms||!p.count||p.count>catalog.type_count||p.count>damage_share_total)return false;
    DamageImpact next{};double remaining=magnitude,transmitted_total=0;uint32_t share_remaining=damage_share_total;
    for(uint32_t i=0;i<p.count;++i){
        const auto &term=p.terms[i];
        if(term.type>=catalog.type_count||!term.share||term.share>share_remaining||(i&&p.terms[i-1].type>=term.type))return false;
        const auto &type=catalog.types[term.type];
        if(!bounded(type.vitality,1)||!bounded(type.tissue,1)||!bounded(type.joint,1)||!bounded(type.release_tissue,1)||!bounded(type.release_joint,1))return false;
        // Split with exact integer remaining shares and a physical residual.
        // Last channel receives the floating-point remainder; this preserves
        // bounded total even for extremely small or large magnitudes.
        const double incident=term.share==share_remaining?remaining:fmin(remaining,remaining*(double(term.share)/share_remaining));
        remaining-=incident;share_remaining-=term.share;
        double transmitted=incident;
        if(incident>0&&transmission&&!transmission(context,term.type,incident,&transmitted))return false;
        if(!bounded(transmitted,incident))return false;
        transmitted_total=bounded_add(transmitted_total,transmitted,magnitude);
        next.vitality=bounded_add(next.vitality,transmitted*type.vitality,magnitude);
        next.tissue=bounded_add(next.tissue,transmitted*type.tissue,magnitude);
        next.joint=bounded_add(next.joint,transmitted*type.joint,magnitude);
        next.release_tissue=bounded_add(next.release_tissue,transmitted*type.tissue*type.release_tissue,magnitude);
        next.release_joint=bounded_add(next.release_joint,transmitted*type.joint*type.release_joint,magnitude);
    }
    if(share_remaining)return false;
    next.vitality=fmin(next.vitality,transmitted_total);next.tissue=fmin(next.tissue,transmitted_total);next.joint=fmin(next.joint,transmitted_total);
    next.release_tissue=fmin(next.release_tissue,next.tissue);next.release_joint=fmin(next.release_joint,next.joint);
    *out=next;return true;
}
}
