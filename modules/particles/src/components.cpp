#include "veingine/particles/components.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>

namespace veingine::particles {
namespace {
bool finite(scene::Vec3 p){return isfinite(p.x)&&isfinite(p.y)&&isfinite(p.z);}
constexpr ecs::EcsComponentDesc descs[]{
    {sizeof(Emitter),alignof(Emitter),ecs::ECS_ARCHETYPE},
    {sizeof(EmitterState),alignof(EmitterState),ecs::ECS_ARCHETYPE},
    {sizeof(Motion),alignof(Motion),ecs::ECS_ARCHETYPE},
    {sizeof(Lifetime),alignof(Lifetime),ecs::ECS_ARCHETYPE},
    {sizeof(Visual),alignof(Visual),ecs::ECS_ARCHETYPE}
};
static_assert(sizeof(descs)/sizeof(*descs)==component_count);
}
ecs::EcsStatus register_components(ecs::EcsWorld *w,const scene::SceneComponents &scene_ids,Components *out){
    if(!w||!out||!scene::scene_components_valid(w,scene_ids))return ecs::ECS_INVALID;
    const ecs::EcsBundleRequirement reqs[]{
        {0,1,true,nullptr},{0,scene_ids.local,false,nullptr},
        {2,3,true,nullptr},{2,4,true,nullptr}
    };
    ecs::EcsComponent ids[component_count]{};
    const auto status=ecs::ecs_register_bundle(w,descs,component_count,reqs,sizeof(reqs)/sizeof(*reqs),ids);
    if(status==ecs::ECS_OK)*out={ids[0],ids[1],ids[2],ids[3],ids[4]};
    return status;
}
bool components_valid(const ecs::EcsWorld *w,const Components &c){
    const ecs::EcsComponent ids[]{c.emitter,c.state,c.motion,c.lifetime,c.visual};
    for(uint32_t i=0;i<component_count;++i){
        if(!ecs::ecs_component_matches(w,ids[i],descs[i]))return false;
        for(uint32_t j=0;j<i;++j)if(ids[i]==ids[j])return false;
    }
    return true;
}
bool visual_valid(const Visual &v){
    if(!isfinite(v.width)||!isfinite(v.height)||v.width<=0||v.height<=0||
       !isfinite(v.rotation)||!isfinite(v.spin)||!isfinite(v.growth)||
       !isfinite(v.fade_in)||!isfinite(v.fade_out)||v.fade_in<0||v.fade_in>1||v.fade_out<0||v.fade_out>1)return false;
    for(float x:v.uv)if(!isfinite(x)||x<0||x>1)return false;
    if(v.uv[0]>=v.uv[2]||v.uv[1]>=v.uv[3])return false;
    for(float x:v.color)if(!isfinite(x)||x<0)return false;
    return v.color[3]<=1;
}
bool emitter_valid(const Emitter &e){
    if(!e.enabled)return true;
    return e.interval_ns&&e.lifetime_ns&&finite(e.velocity_min)&&finite(e.velocity_max)&&finite(e.acceleration)&&
        e.velocity_min.x<=e.velocity_max.x&&e.velocity_min.y<=e.velocity_max.y&&e.velocity_min.z<=e.velocity_max.z&&visual_valid(e.visual);
}
float opacity(const Visual &v,const Lifetime &life){
    if(!life.total_ns||!life.remaining_ns||life.remaining_ns>life.total_ns||
       !isfinite(v.fade_in)||!isfinite(v.fade_out)||v.fade_in<0||v.fade_in>1||v.fade_out<0||v.fade_out>1||
       !isfinite(v.color[3])||v.color[3]<0||v.color[3]>1)return 0;
    const double remain=double(life.remaining_ns)/double(life.total_ns);
    const double age=1.0-remain;
    const double in=v.fade_in>0?fmin(1.0,age/v.fade_in):1.0;
    const double out=v.fade_out>0?fmin(1.0,remain/v.fade_out):1.0;
    return float(double(v.color[3])*in*out);
}
}
