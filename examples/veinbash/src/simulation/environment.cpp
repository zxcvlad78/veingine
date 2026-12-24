#include "simulation/environment.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <float.h>
#include <stddef.h>
#include <math.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
constexpr double tau=6.283185307179586476925286766559;
bool scalar(float v,float max){return isfinite(v)&&v>=0&&v<=max;}
constexpr float tone_rgb_max=8,tone_fog_max=16,tone_sight_max=2;
bool tone_valid(const EnvironmentTone &t,bool combined=false){
    const float *rgb[]{t.direct,t.ambient,t.sky,t.ground,t.fog_color,t.clear};
    for(auto *v:rgb)for(unsigned j=0;j<3;++j)if(!scalar(v[j],combined?tone_rgb_max*tone_rgb_max:tone_rgb_max))return false;
    return scalar(t.fog_density,combined?tone_fog_max*tone_fog_max:tone_fog_max)&&scalar(t.sight,combined?tone_sight_max*tone_sight_max:tone_sight_max);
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
WeatherTiming timing(const EnvironmentRuntime &r,uint32_t i){
    if(r.climate)return r.climate->timings[i];
    const auto &p=r.config->weather[i];
    return {p.weight,p.duration_min_ns,p.duration_max_ns};
}
bool timing_valid(const WeatherTiming &p,uint64_t transition,uint64_t &total){
    total+=p.weight;
    return p.duration_min_ns&&p.duration_min_ns>=transition&&
           p.duration_max_ns>=p.duration_min_ns&&total<=UINT32_MAX;
}
uint64_t duration(const WeatherTiming &p,uint64_t &rng){
    return p.duration_min_ns+random(rng)%(p.duration_max_ns-p.duration_min_ns+1);
}
uint32_t choose(const EnvironmentRuntime &r,uint64_t &rng){
    const auto &c=*r.config;
    uint32_t weight=0;
    for(uint32_t i=0;i<c.weather_count;++i)weight+=timing(r,i).weight;
    uint32_t n=uint32_t(random(rng)%weight);
    for(uint32_t i=0;i<c.weather_count;++i){
        const uint32_t w=timing(r,i).weight;
        if(n<w)return i;
        n-=w;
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
bool checkpoint_scalar_valid(const void *p){
    const auto &s=*static_cast<const EnvironmentState *>(p);
    return s.weather_duration_ns&&s.weather_age_ns<s.weather_duration_ns;
}
bool state_valid(const EnvironmentRuntime &r,const EnvironmentState &s){
    const auto &c=*r.config;
    if(!checkpoint_scalar_valid(&s)||s.day_time_ns>=c.day_duration_ns||
       s.weather_from>=c.weather_count||s.weather_to>=c.weather_count)return false;
    const auto p=timing(r,s.weather_to);
    return s.weather_duration_ns>=p.duration_min_ns&&s.weather_duration_ns<=p.duration_max_ns;
}
using schema::Property;using schema::PropertyType;
constexpr Property checkpoint_fields[]{
    {"day_time_ns","Day clock",PropertyType::u64,offsetof(EnvironmentState,day_time_ns),0},
    {"weather_age_ns","Weather age",PropertyType::u64,offsetof(EnvironmentState,weather_age_ns),0},
    {"weather_duration_ns","Weather duration",PropertyType::u64,offsetof(EnvironmentState,weather_duration_ns),0},
    {"rng","Weather RNG state",PropertyType::u64,offsetof(EnvironmentState,rng),0},
    {"weather_from","Previous authored profile",PropertyType::u32,offsetof(EnvironmentState,weather_from),0},
    {"weather_to","Current authored profile",PropertyType::u32,offsetof(EnvironmentState,weather_to),0}};
bool valid_runtime(const EnvironmentRuntime &r){
    return r.world&&r.config&&r.entity.generation&&r.minimum_duration_ns&&
        ecs::ecs_component_matches(r.world,r.component,{sizeof(EnvironmentState),alignof(EnvironmentState),ecs::ECS_ARCHETYPE});
}
}
const schema::Schema environment_checkpoint_schema{"veinbash.save.environment","Environment checkpoint",checkpoint_fields,nullptr,
    {sizeof(EnvironmentState),alignof(EnvironmentState),ecs::ECS_ARCHETYPE},uint32_t(sizeof(checkpoint_fields)/sizeof(*checkpoint_fields)),
    false,checkpoint_scalar_valid,1};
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
        if(!p.name[0]||!memchr(p.name,0,sizeof(p.name))||
           !timing_valid({p.weight,p.duration_min_ns,p.duration_max_ns},c.transition_ns,total)||
           !tone_valid(p.tone)||!scalar(p.wind,1)||!scalar(p.rain,1))return false;
    }
    if(!total||(c.climate_count&&!c.climates))return false;
    for(uint32_t i=0;i<c.climate_count;++i){
        const auto &climate=c.climates[i];
        if(!climate.generation_version||!climate.timings||climate.weather_count!=c.weather_count)return false;
        if(i&&c.climates[i-1].generation_version>=climate.generation_version)return false;
        uint64_t climate_total=0;
        for(uint32_t j=0;j<climate.weather_count;++j)
            if(!timing_valid(climate.timings[j],c.transition_ns,climate_total))return false;
        if(!climate_total)return false;
    }
    return true;
}
bool environment_create(EnvironmentRuntime *out,ecs::EcsWorld *world,const EnvironmentConfig *c,
                        uint32_t generation_version,uint32_t map_seed){
    if(!out||out->world||!world||!c||!environment_config_valid(*c))return false;
    EnvironmentRuntime next{};next.world=world;next.config=c;
    for(uint32_t i=0;i<c->climate_count;++i)
        if(c->climates[i].generation_version==generation_version)next.climate=c->climates+i;
    next.minimum_duration_ns=timing(next,0).duration_min_ns;
    for(uint32_t i=1;i<c->weather_count;++i){
        const auto minimum=timing(next,i).duration_min_ns;
        if(minimum<next.minimum_duration_ns)next.minimum_duration_ns=minimum;
    }
    EnvironmentState state{};
    const long double day=static_cast<long double>(c->day_duration_ns)*c->initial_phase;
    state.day_time_ns=day>=c->day_duration_ns?c->day_duration_ns-1:uint64_t(day);
    state.rng=c->seed;
    // Explicit climate version and 32-bit map seed occupy independent halves.
    // SplitMix already provides avalanche before the first sampled duration.
    if(next.climate)state.rng^=(uint64_t(generation_version)<<32)|map_seed;
    state.weather_from=state.weather_to=c->initial_weather;
    state.weather_duration_ns=duration(timing(next,state.weather_to),state.rng);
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
    if(!s||!state_valid(r,*s))return false;
    const uint64_t day_step=step%c.day_duration_ns,remaining_day=c.day_duration_ns-s->day_time_ns;
    s->day_time_ns=day_step>=remaining_day?day_step-remaining_day:s->day_time_ns+day_step;
    const uint64_t remaining_weather=s->weather_duration_ns-s->weather_age_ns;
    if(step>=remaining_weather){
        // step <= shortest authored duration guarantees at most one rollover.
        s->weather_from=s->weather_to;s->weather_to=choose(r,s->rng);
        s->weather_age_ns=step-remaining_weather;
        s->weather_duration_ns=duration(timing(r,s->weather_to),s->rng);
    }else s->weather_age_ns+=step;
    sample(c,*s);return true;
}
bool environment_checkpoint_capture(const EnvironmentRuntime &r,EnvironmentState *out){
    if(!out||!valid_runtime(r))return false;
    const auto *state=static_cast<const EnvironmentState *>(ecs::ecs_get_const(r.world,r.entity,r.component));
    if(!state||out==state||!state_valid(r,*state))return false;
    *out=*state;out->sample={};return true;
}
bool environment_checkpoint_restore(EnvironmentRuntime &r,const EnvironmentState &checkpoint){
    if(!valid_runtime(r)||!schema::schema_value_valid(environment_checkpoint_schema,&checkpoint)||
       !state_valid(r,checkpoint))return false;
    auto *state=static_cast<EnvironmentState *>(ecs::ecs_get(r.world,r.entity,r.component));
    if(!state)return false;
    EnvironmentState next=checkpoint;next.sample={};sample(*r.config,next);
    *state=next;return true;
}
const EnvironmentSample *environment_sample(const EnvironmentRuntime &r){
    if(!valid_runtime(r))return nullptr;
    const auto *state=static_cast<const EnvironmentState *>(ecs::ecs_get_const(r.world,r.entity,r.component));
    return state?&state->sample:nullptr;
}
bool environment_sample_valid(const EnvironmentSample &s){
    // Derived tone is the product of two independently bounded authored tones.
    if(!isfinite(s.phase)||s.phase<0||s.phase>=1||!tone_valid(s.tone,true)||
       !scalar(s.wind,1)||!scalar(s.rain,1)||!scalar(s.night,1)||!scalar(s.weather_mix,1)||
       s.weather_from==UINT32_MAX||s.weather_to==UINT32_MAX||(s.weather_from==s.weather_to&&s.weather_mix!=1))return false;
    const auto *sun=s.sun_direction;
    const double sun_norm=hypot(hypot(double(sun[0]),sun[1]),sun[2]);
    const double wind_norm=hypot(double(s.wind_direction[0]),s.wind_direction[1]);
    // Inputs were normalized in double then rounded to float; allow the
    // rounding error of a few component operations, not arbitrary vectors.
    constexpr double normal_tolerance=8.*FLT_EPSILON;
    return isfinite(sun_norm)&&isfinite(wind_norm)&&sun[1]>=0&&fabs(sun_norm-1)<=normal_tolerance&&fabs(wind_norm-1)<=normal_tolerance;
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
