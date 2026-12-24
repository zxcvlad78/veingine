#include "client/render/environment_view.hpp"
#include <math.h>
namespace veingine::examples::veinbash {
bool environment_light_view(const ClientConfig &c,const EnvironmentSample &sample,renderer3d::DirectionalLight *out,scene::Transform *transform){
    if(!out||!transform)return false;
    float q[4]{};if(!environment_light_rotation(sample,q))return false;
    renderer3d::DirectionalLight light{};auto &env=light.environment;env.hemisphere=true;
    for(unsigned i=0;i<3;++i){
        light.color[i]=c.colors.light[i]*c.sun_intensity*sample.tone.direct[i];
        light.ambient[i]=c.colors.ambient[i]*sample.tone.ambient[i];
        env.sky[i]=c.sky[i]*sample.tone.sky[i];
        env.ground[i]=c.bounce[i]*sample.tone.ground[i];
        env.fog_color[i]=c.fog[i]*sample.tone.fog_color[i];
        env.rim_color[i]=c.rim[i]*sample.tone.sky[i];
    }
    env.rim_strength=c.rim_strength;env.rim_power=c.rim_power;
    env.fog_density=c.fog_density*sample.tone.fog_density;
    env.fog_height_falloff=c.fog_falloff;env.fog_base_height=c.fog_base;
    transform->rotation={q[0],q[1],q[2],q[3]};*out=light;return true;
}
bool environment_draw_settings(const ClientConfig &c,const EnvironmentConfig &environment,const EnvironmentSample &sample,EnvironmentDrawSettings *out){
    if(!out||sample.weather_from>=environment.weather_count||sample.weather_to>=environment.weather_count)return false;
    EnvironmentDrawSettings settings{};settings.rain=environment.rain_fx;
    for(unsigned i=0;i<3;++i){
        settings.clear[i]=c.colors.clear[i]*sample.tone.clear[i];
        settings.rain.colour[i]=fminf(16.f,settings.rain.colour[i]*sample.tone.sky[i]);
    }
    settings.wind={sample.wind,{sample.wind_direction[0],sample.wind_direction[1]}};
    *out=settings;return true;
}
}
