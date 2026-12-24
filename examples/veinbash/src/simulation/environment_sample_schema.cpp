#include "simulation/environment.hpp"
#include <stddef.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
#define SAMPLE_FIELD(member,type) {#member,#member,PropertyType::type,offsetof(EnvironmentSample,member),0}
#define SAMPLE_VECTOR(member,axis,index) {#member "." #axis,#member " " #axis,PropertyType::f32,offsetof(EnvironmentSample,member)+sizeof(float)*index,0}
#define TONE_VECTOR(member,axis,index) {"tone." #member "." #axis,#member " " #axis,PropertyType::f32,offsetof(EnvironmentSample,tone)+offsetof(EnvironmentTone,member)+sizeof(float)*index,0}
#define TONE_RGB(member) TONE_VECTOR(member,r,0),TONE_VECTOR(member,g,1),TONE_VECTOR(member,b,2)
#define TONE_FIELD(member) {"tone." #member,#member,PropertyType::f32,offsetof(EnvironmentSample,tone)+offsetof(EnvironmentTone,member),0}
constexpr Property fields[]{
    SAMPLE_FIELD(phase,f64),
    SAMPLE_VECTOR(sun_direction,x,0),SAMPLE_VECTOR(sun_direction,y,1),SAMPLE_VECTOR(sun_direction,z,2),
    TONE_RGB(direct),TONE_RGB(ambient),TONE_RGB(sky),TONE_RGB(ground),TONE_RGB(fog_color),TONE_RGB(clear),
    TONE_FIELD(fog_density),TONE_FIELD(sight),
    SAMPLE_FIELD(wind,f32),SAMPLE_VECTOR(wind_direction,x,0),SAMPLE_VECTOR(wind_direction,z,1),
    SAMPLE_FIELD(rain,f32),SAMPLE_FIELD(night,f32),
    SAMPLE_FIELD(weather_from,u32),SAMPLE_FIELD(weather_to,u32),SAMPLE_FIELD(weather_mix,f32)};
#undef TONE_FIELD
#undef TONE_RGB
#undef TONE_VECTOR
#undef SAMPLE_VECTOR
#undef SAMPLE_FIELD
bool valid(const void *p){return environment_sample_valid(*static_cast<const EnvironmentSample *>(p));}
}
const schema::Schema environment_sample_schema{"veinbash.view.environment","Current visible environment",fields,nullptr,
    {sizeof(EnvironmentSample),alignof(EnvironmentSample),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid};
}
