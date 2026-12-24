#include "simulation/environment.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Environment: %s\n",label);exit(1);}}
constexpr uint64_t sec=1000000000;
static const v::EnvironmentState &state(const v::EnvironmentRuntime &r){
    const auto *s=static_cast<const v::EnvironmentState *>(e::ecs_get_const(r.world,r.entity,r.component));
    check(s,"authoritative ECS component");return *s;
}
static bool same_sample(const v::EnvironmentSample &a,const v::EnvironmentSample &b){
    if(a.phase!=b.phase||a.wind!=b.wind||a.rain!=b.rain||a.night!=b.night||
       a.weather_from!=b.weather_from||a.weather_to!=b.weather_to||a.weather_mix!=b.weather_mix||
       a.tone.sight!=b.tone.sight||a.tone.fog_density!=b.tone.fog_density)return false;
    for(unsigned i=0;i<2;++i)if(a.wind_direction[i]!=b.wind_direction[i])return false;
    const float *aa[]{a.sun_direction,a.tone.direct,a.tone.ambient,a.tone.sky,a.tone.ground,a.tone.fog_color,a.tone.clear};
    const float *bb[]{b.sun_direction,b.tone.direct,b.tone.ambient,b.tone.sky,b.tone.ground,b.tone.fog_color,b.tone.clear};
    for(unsigned i=0;i<7;++i)for(unsigned j=0;j<3;++j)if(aa[i][j]!=bb[i][j])return false;
    return true;
}
static bool same_state(const v::EnvironmentState &a,const v::EnvironmentState &b){
    return a.day_time_ns==b.day_time_ns&&a.weather_age_ns==b.weather_age_ns&&
        a.weather_duration_ns==b.weather_duration_ns&&a.rng==b.rng&&a.weather_from==b.weather_from&&
        a.weather_to==b.weather_to&&same_sample(a.sample,b.sample);
}
static void checkpoint_test(const v::EnvironmentConfig &base){
    namespace schema=veingine::schema;
    // Multiple nonzero weights and genuinely variable durations: a restored
    // RNG must reproduce future choices, not just resume one forced profile.
    v::WeatherProfile profiles[]{base.weather[0],base.weather[1],base.weather[2]};
    for(uint32_t i=0;i<3;++i){profiles[i].weight=2+i;profiles[i].duration_min_ns=sec;profiles[i].duration_max_ns=(i+2)*sec;}
    auto cfg=base;cfg.climates=nullptr;cfg.climate_count=0;cfg.weather=profiles;cfg.weather_count=3;cfg.initial_weather=0;cfg.seed=UINT64_C(0xa124abb569501bde);
    cfg.transition_ns=sec/2;cfg.day_duration_ns=7*sec;cfg.initial_phase=.73;
    check(v::environment_config_valid(cfg),"variable weather checkpoint fixture");
    auto *world=e::ecs_create({3,2,3}),*other=e::ecs_create({3,2,3});v::EnvironmentRuntime source{},restored{};
    check(world&&other&&v::environment_create(&source,world,&cfg)&&v::environment_create(&restored,other,&cfg),"fresh actual singleton pair");
    bool in_transition=false;
    for(uint32_t i=0;i<1000;++i){
        check(v::environment_tick(source,sec/8),"advance variable weather");
        const auto *sample=v::environment_sample(source);
        if(sample->weather_mix>0&&sample->weather_mix<1){in_transition=true;break;}
    }
    check(in_transition&&v::environment_tick(restored,sec/8)&&!same_state(state(source),state(restored)),
          "capture during active transition, destination differs");
    v::EnvironmentState saved{},decoded{};
    check(schema::schema_valid(v::environment_checkpoint_schema)&&
          v::environment_checkpoint_capture(source,&saved),"actual portable checkpoint capture");
    size_t wire_size{};
    check(schema::schema_wire_size(v::environment_checkpoint_schema,&wire_size)&&wire_size==4*sizeof(uint64_t)+2*sizeof(uint32_t),
          "only six durable scalars encoded, sample excluded");
    auto *wire=static_cast<uint8_t *>(malloc(wire_size));check(wire,"wire scratch");
    check(schema::schema_wire_encode(v::environment_checkpoint_schema,&saved,wire,wire_size)&&
          !schema::schema_wire_decode(v::environment_checkpoint_schema,wire,wire_size-1,&decoded)&&
          schema::schema_wire_decode(v::environment_checkpoint_schema,wire,wire_size,&decoded),"exact shared schema codec");
    free(wire);
    const auto old=state(restored);
    auto malformed=decoded;malformed.day_time_ns=cfg.day_duration_ns;
    check(!v::environment_checkpoint_restore(restored,malformed)&&same_state(old,state(restored)),"out-of-range day transactional rejection");
    malformed=decoded;malformed.weather_to=cfg.weather_count;
    check(!v::environment_checkpoint_restore(restored,malformed)&&same_state(old,state(restored)),"unknown current profile rejected");
    malformed=decoded;malformed.weather_from=cfg.weather_count;
    check(!v::environment_checkpoint_restore(restored,malformed)&&same_state(old,state(restored)),"unknown prior profile rejected");
    malformed=decoded;malformed.weather_age_ns=malformed.weather_duration_ns;
    check(!v::environment_checkpoint_restore(restored,malformed)&&same_state(old,state(restored)),"elapsed at deadline rejected");
    malformed=decoded;malformed.weather_age_ns=0;malformed.weather_duration_ns=profiles[malformed.weather_to].duration_min_ns-1;
    check(!v::environment_checkpoint_restore(restored,malformed)&&same_state(old,state(restored)),"duration below authored bound rejected");
    malformed=decoded;malformed.weather_duration_ns=profiles[malformed.weather_to].duration_max_ns+1;
    check(!v::environment_checkpoint_restore(restored,malformed)&&same_state(old,state(restored)),"duration above authored bound rejected");
    decoded.sample.rain=NAN;decoded.sample.phase=NAN;decoded.sample.weather_to=UINT32_MAX;
    check(v::environment_checkpoint_restore(restored,decoded)&&same_state(state(source),state(restored)),
          "restored active transition recomputes all sample values, ignores supplied sample");
    uint32_t rollovers=0,wraps=0,profile_mask=0;const uint64_t steps[]{sec/8,sec/4,3*sec/4,sec,0,sec/2};
    const auto allocated=e::ecs_stats(other).allocated_bytes;
    for(uint32_t i=0;i<1000;++i){
        const auto rng=state(source).rng,day=state(source).day_time_ns;
        const auto step=steps[i%(sizeof(steps)/sizeof(*steps))];
        check(v::environment_tick(source,step)&&v::environment_tick(restored,step)&&
              same_state(state(source),state(restored)),"every continued deterministic tick and sample");
        const auto &now=state(source);
        if(now.rng!=rng)++rollovers;
        if(now.day_time_ns<day)++wraps;
        profile_mask|=1u<<now.weather_to;
    }
    check(rollovers>10&&wraps>10&&profile_mask==7&&allocated==e::ecs_stats(other).allocated_bytes,
          "many variable-duration transitions and day wraps, all weighted profiles, bounded memory");
    check(e::ecs_despawn(other,restored.entity)==e::ECS_OK&&
          !v::environment_checkpoint_capture(restored,&saved)&&!v::environment_checkpoint_restore(restored,decoded),
          "stale checkpoint singleton rejected");
    e::ecs_destroy(other);e::ecs_destroy(world);
    printf("Environment checkpoint: portable six scalar fields, %u deterministic weather rollovers/%u day wraps, all profiles, exact sample replay PASS\n",rollovers,wraps);
}
static void climate_test(const v::EnvironmentConfig &base){
    check(base.climate_count==1&&base.climates[0].generation_version==4,"authored climate selection");
    // All versions without an authored climate retain exact prior RNG and timing.
    auto legacy=base;legacy.climates=nullptr;legacy.climate_count=0;
    for(uint32_t version=0;version<4;++version){
        auto *w=e::ecs_create({3,2,3}),*other=e::ecs_create({3,2,3});v::EnvironmentRuntime a{},b{};
        check(w&&other&&v::environment_create(&a,w,&base,version,UINT32_MAX)&&
              v::environment_create(&b,other,&legacy),"legacy singleton pair");
        for(unsigned i=0;i<10000;++i)check(v::environment_tick(a,sec)&&v::environment_tick(b,sec)&&
              same_state(state(a),state(b)),"legacy exact weather replay");
        e::ecs_destroy(w);e::ecs_destroy(other);
    }
    const auto &climate=base.climates[0];
    auto invalid=base;v::MapClimate bad=climate;invalid.climates=&bad;
    bad.weather_count--;
    check(!v::environment_config_valid(invalid),"incomplete climate profile array");
    bad=climate;v::WeatherTiming wrong[5]{};
    check(climate.weather_count==sizeof(wrong)/sizeof(*wrong),"test fixture climate width");
    memcpy(wrong,climate.timings,sizeof(wrong));bad.timings=wrong;
    wrong[0].duration_min_ns=1;
    check(!v::environment_config_valid(invalid),"climate duration shorter than transition");
    memcpy(wrong,climate.timings,sizeof(wrong));for(auto &entry:wrong)entry.weight=0;
    check(!v::environment_config_valid(invalid),"empty climate weight distribution");
    auto *w=e::ecs_create({3,2,3}),*other=e::ecs_create({3,2,3}),*third=e::ecs_create({3,2,3});
    v::EnvironmentRuntime a{},b{},c{};
    check(w&&other&&third&&v::environment_create(&a,w,&base,4,0)&&
          v::environment_create(&b,other,&base,4,0)&&v::environment_create(&c,third,&base,4,42),"map-climate seeded singleton trio");
    uint32_t choices[2][5]{},rain_seconds[2]{},rollovers[2]{},differences{};
    const auto bytes=e::ecs_stats(w).allocated_bytes;
    for(uint32_t i=0;i<120000;++i){
        const auto rng_a=state(a).rng,rng_c=state(c).rng;
        check(v::environment_tick(a,sec)&&v::environment_tick(b,sec)&&v::environment_tick(c,sec)&&
              same_state(state(a),state(b)),"same map seed exact state/sample replay");
        const auto &as=state(a),&cs=state(c);
        if(!same_state(as,cs))++differences;
        const v::EnvironmentState *states[]{&as,&cs};const uint64_t before[]{rng_a,rng_c};
        for(unsigned j=0;j<2;++j){
            const auto &s=*states[j];const auto &t=climate.timings[s.weather_to];
            check(s.weather_duration_ns>=t.duration_min_ns&&s.weather_duration_ns<=t.duration_max_ns,"authored climate duration bounds");
            if(s.sample.rain>=.4f)++rain_seconds[j];
            if(s.rng!=before[j]){++rollovers[j];++choices[j][s.weather_to];}
        }
        if(i==4607){
            v::EnvironmentState saved{};check(v::environment_checkpoint_capture(a,&saved),"actual map climate checkpoint");
            check(v::environment_checkpoint_restore(b,saved)&&same_state(state(a),state(b)),"map-climate checkpoint resume");
        }
    }
    for(unsigned j=0;j<2;++j){
        check(rollovers[j]>500&&rain_seconds[j]>12000&&choices[j][2]>choices[j][3]&&
              choices[j][4]>choices[j][3],"long weather distribution and rain");
        printf("Weather map seed %u: rolls=%u, rain-seconds=%u, choices=%u/%u/%u/%u/%u\n",
            j?42:0,rollovers[j],rain_seconds[j],choices[j][0],choices[j][1],choices[j][2],choices[j][3],choices[j][4]);
    }
    check(differences>100000&&bytes==e::ecs_stats(w).allocated_bytes,"different map seed, no tick allocations");
    e::ecs_destroy(w);e::ecs_destroy(other);e::ecs_destroy(third);
}
int main(int argc,char **argv){
    check(argc==2,"asset root argument");
    auto *server=a::asset_server_create({argv[1],3,2,1,1,1024,64*1024,4*1024*1024,4096});
    a::AssetTypeId type{};a::AssetHandle handle{};a::AssetInfo info{};
    check(server&&a::asset_register(server,v::environment_config_loader(),&type)==a::ASSET_OK&&
          a::asset_request(server,type,"environment.lua",0,&handle)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,handle,&info,5000)&&info.state==a::ASSET_READY,
          "authored environment loaded via restricted Lua AssetServer");
    const auto *cfg=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,handle,type));
    check(cfg&&v::environment_config_valid(*cfg),"validated configuration");
    checkpoint_test(*cfg);
    climate_test(*cfg);
    // Make a small independently parameterized scenario. At 2s clear transitions
    // to the only weighted rainy profile; no gameplay code knows profile names.
    v::WeatherProfile profiles[]{cfg->weather[0],cfg->weather[2]};
    profiles[0].weight=0;profiles[0].duration_min_ns=profiles[0].duration_max_ns=2*sec;
    profiles[1].weight=1;profiles[1].duration_min_ns=profiles[1].duration_max_ns=4*sec;
    auto scenario=*cfg;scenario.climates=nullptr;scenario.climate_count=0;scenario.weather=profiles;scenario.weather_count=2;scenario.initial_weather=0;
    scenario.transition_ns=sec;scenario.day_duration_ns=8*sec;scenario.initial_phase=.5;
    check(v::environment_config_valid(scenario),"independent timeline");
    auto invalid=scenario;invalid.transition_ns=3*sec;
    check(!v::environment_config_valid(invalid),"oversized transition rejected");
    invalid=scenario;invalid.initial_phase=1;
    check(!v::environment_config_valid(invalid),"invalid initial phase rejected");
    invalid=scenario;invalid.wind_direction[0]=invalid.wind_direction[1]=0;
    check(!v::environment_config_valid(invalid),"invalid wind direction rejected");
    auto *world=e::ecs_create({3,2,3}),*other=e::ecs_create({3,2,3});v::EnvironmentRuntime x{},y{};
    check(world&&other&&v::environment_create(&x,world,&scenario)&&v::environment_create(&y,other,&scenario),"ECS clocks");
    const auto initial=*v::environment_sample(x);
    check(initial.phase==.5&&initial.night==0&&initial.rain==0&&initial.tone.sight==1&&
          initial.tone.direct[0]==1&&initial.tone.fog_density==1&&
          fabs(initial.sun_direction[0]-.41949539)<1e-6&&fabs(initial.sun_direction[1]-.76198196)<1e-6,
          "initial exact noon lighting and full visibility");
    float rotation[4]{};
    check(v::environment_light_rotation(initial,rotation)&&fabs(rotation[0]*rotation[0]+rotation[1]*rotation[1]+
          rotation[2]*rotation[2]+rotation[3]*rotation[3]-1)<1e-6,"sun quaternion unit length");
    const auto bytes=e::ecs_stats(world).allocated_bytes;
    check(!v::environment_tick(x,3*sec)&&state(x).day_time_ns==4*sec,"oversized tick transactional rejection");
    for(unsigned i=0;i<8;++i)check(v::environment_tick(x,sec/4),"quarter step");
    for(unsigned i=0;i<4;++i)check(v::environment_tick(y,sec/2),"half step");
    const auto first=*v::environment_sample(x);
    check(first.weather_from==0&&first.weather_to==1&&first.rain==0&&first.weather_mix==0&&state(x).rng==state(y).rng,
          "deterministic transition boundary and no precipitation pop");
    check(v::environment_tick(x,sec/2)&&v::environment_tick(y,sec/4)&&v::environment_tick(y,sec/4),
          "split ticks");
    const auto half=*v::environment_sample(x),half_other=*v::environment_sample(y);
    check(half.weather_mix==.5f&&fabs(half.rain-profiles[1].rain*.5)<1e-6&&
          half.rain==half_other.rain&&half.night==half_other.night&&half.phase==half_other.phase&&
          half.tone.sight==half_other.tone.sight&&half.tone.sight<1,"smooth weather and visibility blend, split invariant");
    check(v::environment_tick(x,sec/2)&&v::environment_tick(y,sec/2),"complete transition");
    const auto wet=*v::environment_sample(x);
    check(wet.weather_mix==1&&wet.rain==profiles[1].rain&&wet.wind==profiles[1].wind&&wet.night>0&&
          wet.tone.direct[0]<initial.tone.direct[0]&&wet.tone.sight<initial.tone.sight,
          "daylight changes physically observable parameters");
    check(v::environment_tick(x,sec)&&v::environment_tick(y,sec),"midnight");
    const auto midnight=*v::environment_sample(x);
    check(midnight.phase==0&&midnight.night==1&&midnight.weather_mix==1&&midnight.tone.sight<=wet.tone.sight&&midnight.tone.sight<initial.tone.sight,
          "day wraps exactly, night reduces actual sight");
    for(unsigned i=0;i<800;++i)check(v::environment_tick(x,sec/4),"many weather/day cycles");
    for(unsigned i=0;i<400;++i)check(v::environment_tick(y,sec/2),"split replay");
    check(state(x).day_time_ns==state(y).day_time_ns&&state(x).weather_age_ns==state(y).weather_age_ns&&
          state(x).weather_duration_ns==state(y).weather_duration_ns&&state(x).rng==state(y).rng&&
          v::environment_sample(x)->rain==v::environment_sample(y)->rain&&
          e::ecs_stats(world).allocated_bytes==bytes&&e::ecs_stats(world).entities==1,"deterministic ECS replay; bounded memory");
    check(e::ecs_despawn(world,x.entity)==e::ECS_OK&&!v::environment_sample(x)&&!v::environment_tick(x,1),"stale singleton rejected");
    e::ecs_destroy(world);e::ecs_destroy(other);a::asset_server_destroy(server);
    printf("Environment: noon/night, smooth seeded weather, split deterministic replay, visibility scale %.3f, zero tick allocations PASS\n",
           midnight.tone.sight);
}
