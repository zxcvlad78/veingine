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
    // Make a small independently parameterized scenario. At 2s clear transitions
    // to the only weighted rainy profile; no gameplay code knows profile names.
    v::WeatherProfile profiles[]{cfg->weather[0],cfg->weather[2]};
    profiles[0].weight=0;profiles[0].duration_min_ns=profiles[0].duration_max_ns=2*sec;
    profiles[1].weight=1;profiles[1].duration_min_ns=profiles[1].duration_max_ns=4*sec;
    auto scenario=*cfg;scenario.weather=profiles;scenario.weather_count=2;scenario.initial_weather=0;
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
