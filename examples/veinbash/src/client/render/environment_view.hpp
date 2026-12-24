#pragma once
#include "content/client_config.hpp"
#include "simulation/environment.hpp"
#include "veingine/renderer3d/components.hpp"
#include "veingine/renderer3d/material.hpp"
namespace veingine::examples::veinbash {
// One presentation mapping used by the local authoritative match and the
// remote replicated view; simulation retains only EnvironmentSample.
struct EnvironmentDrawSettings {
    float clear[3];renderer3d::PbrWind wind;RainSettings rain;
};
bool environment_light_view(const ClientConfig &,const EnvironmentSample &,renderer3d::DirectionalLight *,scene::Transform *);
bool environment_draw_settings(const ClientConfig &,const EnvironmentConfig &,const EnvironmentSample &,EnvironmentDrawSettings *);
}
