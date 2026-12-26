#include "client/diagnostics/shadow_probe.hpp"
#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/app/world_runtime.hpp"
#include "client/render/render.hpp"
#include "simulation/world/fog.hpp"

namespace veingine::examples::veinbash::client {
bool smoke_environment(Client &c,uint64_t step_ns,const char *prefix){
    if(c.selection.count!=1||!c.environment_config)return false;
    auto frame=[&](const char *name){
        char path[1024]{};const char *output=nullptr;
        if(prefix){const int n=snprintf(path,sizeof(path),"%s-%s.bmp",prefix,name);if(n<0||size_t(n)>=sizeof(path))return false;output=path;}
        return draw(&c,nullptr)&&capture(c,output)&&(!prefix||shadow_probe(*c.config,c.shadow,name));
    };
    // Capture the same committed weather/pose at authored zoom limits,
    // without advancing simulation. Only the explicit capture probe does this.
    auto zoom=[&](const char *condition){
        if(!prefix)return true;
        const float saved=c.height;
        char name[64]{};
        const int n=snprintf(name,sizeof(name),"%s-close",condition);
        c.height=c.config->min_height;
        bool ok=n>0&&size_t(n)<sizeof(name)&&frame(name);
        const int m=snprintf(name,sizeof(name),"%s-far",condition);
        c.height=c.config->max_height;
        ok=ok&&m>0&&size_t(m)<sizeof(name)&&frame(name);
        c.height=saved;
        return ok;
    };
    const auto selected=c.selection.entries[0];
    if(!frame("day-0")||!client_portrait_texture(&c.portrait,selected)||!c.portrait.head.submitted)return false;
    const uint32_t first_refresh=c.portrait.head.refreshed;
    for(uint64_t i=0;i<500000000ULL/step_ns;++i)if(!smoke_tick(c,step_ns))return false;
    const uint64_t period=(1000000000ULL+c.config->portrait.refresh_hz-1)/c.config->portrait.refresh_hz;
    const uint64_t now=SDL_GetTicksNS();
    if(now>=c.portrait.head.rendered_ns&&now-c.portrait.head.rendered_ns<period)SDL_DelayNS(period-(now-c.portrait.head.rendered_ns));
    if(!frame("day-1")||c.portrait.head.refreshed<=first_refresh||!client_portrait_texture(&c.portrait,selected)||!zoom("day"))return false;
    auto advance=[&](uint64_t dt){
        if(!environment_tick(c.match->environment,dt))return false;
        c.visual_seconds+=double(dt)*1e-9;
        return true;
    };
    const uint64_t stride=c.match->environment.minimum_duration_ns<1000000000ULL?c.match->environment.minimum_duration_ns:1000000000ULL;
    if(!stride)return false;
    // Search at most four authored days for the deterministic weather/clock.
    const uint64_t day_steps=c.environment_config->day_duration_ns/stride+1;
    if(day_steps>100000)return false;
    auto find=[&](bool rain){
        for(uint64_t i=0;i<4*day_steps;++i){
            const auto *w=environment_sample(c.match->environment);if(!w)return false;
            if(rain?(w->rain>=.4f&&w->night<.5f):(w->night>=.8f&&w->rain==0.f))return true;
            if(!advance(stride))return false;
        }
        return false;
    };
    auto publish=[&](){return apply_environment(c)&&fog_update(c.match->fog,c.match->world,current_sight(c));};
    if(!find(true)||!publish()||!frame("rain-0")||!c.weather_fx.submitted)return false;
    const auto rain=*environment_sample(c.match->environment);
    const uint64_t motion=stride<350000000ULL?stride:350000000ULL;
    if(!advance(motion)||!publish()||!frame("rain-1")||!c.weather_fx.submitted||!zoom("rain"))return false;
    if(!find(false)||!publish()||!frame("night")||c.weather_fx.submitted||!zoom("night"))return false;
    const auto *night=environment_sample(c.match->environment);
    printf("Veinbash GPU environment: live portrait refresh + actual rain %.2f/wind %.2f, night %.2f/sight %.3f, temporal captures PASS\n",rain.rain,rain.wind,night->night,night->tone.sight);
    return true;
}
} // namespace veingine::examples::veinbash::client
