#include "simulation/environment.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <float.h>
#include <math.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
constexpr double tau=6.283185307179586476925286766559;
bool scalar(float v,float max){return isfinite(v)&&v>=0&&v<=max;}
bool tone_valid(const EnvironmentTone &t){
    const float *rgb[]{t.direct,t.ambient,t.sky,t.ground,t.fog_color,t.clear};
    for(auto *v:rgb)for(unsigned j=0;j<3;++j)if(!scalar(v[j],8))return false;
    return scalar(t.fog_density,16)&&scalar(t.sight,2);
}
float mix(float a,float b,double t){return float(double(a)+(double(b)-a)*t);}
double smooth(double t){t=fmax(0.,fmin(1.,t));return t*t*(3.-2.*t);}
EnvironmentTone multiply_lerp(const EnvironmentTone &a,const EnvironmentTone &b,double day_t,
                       const EnvironmentTone &c,const EnvironmentTone &d,double weather_t){
    EnvironmentTone result{};
    const float *aa[]{a.direct,a.ambient,a.sky,a.ground,a.fog_color,a.clear};
    const float *bb[]{b.direct,b.ambient,b.sky,b.ground,b.fog_color,b.clear};
    const float *cc[]{c.direct,c.ambient,c.sky,c.ground,c.fog_color,c.clear};
    const float *dd[]{d.direct,d.ambient,d.sky,d.ground,d.fog_color,d.clear};
    float *out[]{result.direct,result.ambient,result.sky,result.ground,result.fog_color,result.clear};
    for(unsigned i=0;i<6;++i)for(unsigned j=0;j<3;++j)out[i][j]=mix(aa[i][j],bb[i][j],day_t)*mix(cc[i][j],dd[i][j],weather_t);
    result.fog_density=mix(a.fog_density,b.fog_density,day_t)*mix(c.fog_density,d.fog_density,weather_t);
    result.sight=mix(a.sight,b.sight,day_t)*mix(c.sight,d.sight,weather_t);
    return result;
}
// SplitMix64 (Steele, Lea, Flood), deterministic integer-only state transition.
uint64_t random(uint64_t &s){
    uint64_t z=(s+=UINT64_C(0x9e3779b97f4a7c15));
    z=(z^(z>>30))*UINT64_C(0xbf58476d1ce4e5b9);
    z=(z^(z>>27))*UINT64_C(0x94d049bb133111eb);
    return z^(z>>31);
}
uint64_t duration(const WeatherProfile &p,uint64_t &rng){
    return p.duration_min_ns+random(rng)%(p.duration_max_ns-p.duration_min_ns+1);
}
uint32_t choose(const EnvironmentConfig &c,uint64_t &rng){
    uint32_t weight=0;
    for(uint32_t i=0;i<c.weather_count;++i)weight+=c.weather[i].weight;
    uint32_t n=uint32_t(random(rng)%weight);
    for(uint32_t i=0;i<c.weather_count;++i){
        if(n<c.weather[i].weight)return i;
        n-=c.weather[i].weight;
    }
    return c.weather_count-1; // unreachable for validated nonzero total
}
void sample(const EnvironmentConfig &c,EnvironmentState &s){
    const double phase=fmin(nextafter(1.,0.),double(s.day_time_ns)/double(c.day_duration_ns));
    uint32_t lo=0,hi=c.day_count;
    while(lo+1<hi){const uint32_t mid=lo+(hi-lo)/2;if(c.day_keys[mid].phase<=phase)lo=mid;else hi=mid;}
    const DayKey &a=c.day_keys[lo],&b=c.day_keys[(lo+1)%c.day_count];
    const double end=lo+1==c.day_count?1.:b.phase;
    const double t=smooth((phase-a.phase)/(end-a.phase));
    const auto &old=c.weather[s.weather_from],&next=c.weather[s.weather_to];
    const double w=s.weather_from==s.weather_to?1.:smooth(double(s.weather_age_ns)/c.transition_ns);
    auto &out=s.sample;
    out.phase=phase;out.night=mix(a.night,b.night,t);
    const double az=a.azimuth+remainder(double(b.azimuth)-a.azimuth,tau)*t;
    const double el=mix(a.elevation,b.elevation,t);
    out.sun_direction[0]=float(sin(az)*cos(el));out.sun_direction[1]=float(sin(el));
    out.sun_direction[2]=float(cos(az)*cos(el));
    out.tone=multiply_lerp(a.tone,b.tone,t,old.tone,next.tone,w);
    // A sight scale changes only on authored discrete steps; stationary vision
    // maps retain their cached exact distance transform between those changes.
    out.tone.sight=roundf(out.tone.sight*c.sight_steps)/c.sight_steps;
    out.wind=mix(old.wind,next.wind,w);out.rain=mix(old.rain,next.rain,w);
    const double len=hypot(double(c.wind_direction[0]),double(c.wind_direction[1]));
    out.wind_direction[0]=float(c.wind_direction[0]/len);out.wind_direction[1]=float(c.wind_direction[1]/len);
    out.weather_from=s.weather_from;out.weather_to=s.weather_to;out.weather_mix=float(w);
}
bool valid_runtime(const EnvironmentRuntime &r){
    return r.world&&r.config&&r.entity.generation&&r.minimum_duration_ns&&
        ecs::ecs_component_matches(r.world,r.component,{sizeof(EnvironmentState),alignof(EnvironmentState),ecs::ECS_ARCHETYPE});
}
}
bool environment_config_valid(const EnvironmentConfig &c){
    if(!c.day_keys||c.day_count<2||!c.weather||!c.weather_count||c.initial_weather>=c.weather_count||
       !c.day_duration_ns||!c.transition_ns||!c.sight_steps||c.sight_steps>1024||
       !isfinite(c.initial_phase)||c.initial_phase<0||c.initial_phase>=1||c.day_keys[0].phase!=0||
       !isfinite(c.wind_direction[0])||!isfinite(c.wind_direction[1])||
       hypot(double(c.wind_direction[0]),double(c.wind_direction[1]))<=0||!rain_settings_valid(c.rain_fx))return false;
    for(uint32_t i=0;i<c.day_count;++i){
        const auto &k=c.day_keys[i];
        if(!isfinite(k.phase)||k.phase<0||k.phase>=1||(i&&k.phase<=c.day_keys[i-1].phase)||
           !isfinite(k.azimuth)||fabs(k.azimuth)>float(tau)||!isfinite(k.elevation)||k.elevation<0||k.elevation>float(tau/4)||
           !tone_valid(k.tone)||!scalar(k.night,1))return false;
    }
    uint64_t total=0;
    for(uint32_t i=0;i<c.weather_count;++i){
        const auto &p=c.weather[i];
        total+=p.weight;
        if(!p.name[0]||!memchr(p.name,0,sizeof(p.name))||!p.duration_min_ns||
           p.duration_min_ns<c.transition_ns||p.duration_max_ns<p.duration_min_ns||
           !tone_valid(p.tone)||!scalar(p.wind,1)||!scalar(p.rain,1)||total>UINT32_MAX)return false;
    }
    return total!=0;
}
bool environment_create(EnvironmentRuntime *out,ecs::EcsWorld *world,const EnvironmentConfig *c){
    if(!out||out->world||!world||!c||!environment_config_valid(*c))return false;
    EnvironmentRuntime next{};next.world=world;next.config=c;
    next.minimum_duration_ns=c->weather[0].duration_min_ns;
    for(uint32_t i=1;i<c->weather_count;++i)
        if(c->weather[i].duration_min_ns<next.minimum_duration_ns)next.minimum_duration_ns=c->weather[i].duration_min_ns;
    EnvironmentState state{};
    const long double day=static_cast<long double>(c->day_duration_ns)*c->initial_phase;
    state.day_time_ns=day>=c->day_duration_ns?c->day_duration_ns-1:uint64_t(day);
    state.rng=c->seed;state.weather_from=state.weather_to=c->initial_weather;
    state.weather_duration_ns=duration(c->weather[state.weather_to],state.rng);
    sample(*c,state);
    if(ecs::ecs_register(world,{sizeof(EnvironmentState),alignof(EnvironmentState),ecs::ECS_ARCHETYPE},&next.component)!=ecs::ECS_OK||
       ecs::ecs_spawn(world,{&next.component,1},&next.entity)!=ecs::ECS_OK)return false;
    if(ecs::ecs_set(world,next.entity,next.component,&state)!=ecs::ECS_OK){ecs::ecs_despawn(world,next.entity);return false;}
    *out=next;return true;
}
bool environment_tick(EnvironmentRuntime &r,uint64_t step){
    if(!valid_runtime(r)||step>r.minimum_duration_ns)return false;
    auto *s=static_cast<EnvironmentState *>(ecs::ecs_get(r.world,r.entity,r.component));
    const auto &c=*r.config;
    if(!s||s->day_time_ns>=c.day_duration_ns||s->weather_to>=c.weather_count||
       s->weather_from>=c.weather_count||s->weather_duration_ns<c.weather[s->weather_to].duration_min_ns||
       s->weather_duration_ns>c.weather[s->weather_to].duration_max_ns||
       s->weather_age_ns>=s->weather_duration_ns)return false;
    const uint64_t day_step=step%c.day_duration_ns,remaining_day=c.day_duration_ns-s->day_time_ns;
    s->day_time_ns=day_step>=remaining_day?day_step-remaining_day:s->day_time_ns+day_step;
    const uint64_t remaining_weather=s->weather_duration_ns-s->weather_age_ns;
    if(step>=remaining_weather){
        // step <= shortest authored duration guarantees at most one rollover.
        s->weather_from=s->weather_to;s->weather_to=choose(c,s->rng);
        s->weather_age_ns=step-remaining_weather;
        s->weather_duration_ns=duration(c.weather[s->weather_to],s->rng);
    }else s->weather_age_ns+=step;
    sample(c,*s);return true;
}
const EnvironmentSample *environment_sample(const EnvironmentRuntime &r){
    if(!valid_runtime(r))return nullptr;
    const auto *state=static_cast<const EnvironmentState *>(ecs::ecs_get_const(r.world,r.entity,r.component));
    return state?&state->sample:nullptr;
}
bool environment_light_rotation(const EnvironmentSample &s,float out[4]){
    if(!out)return false;
    const auto *v=s.sun_direction;
    const double norm=hypot(hypot(double(v[0]),v[1]),v[2]);
    if(!(norm>0)||!isfinite(norm))return false;
    const double z=v[2]/norm;
    if(z<=-1.+1e-12){out[0]=0;out[1]=1;out[2]=0;out[3]=0;return true;}
    const double w=sqrt((1.+z)*.5);
    out[0]=float(-v[1]/norm/(2.*w));out[1]=float(v[0]/norm/(2.*w));out[2]=0;out[3]=float(w);
    return true;
}
}
