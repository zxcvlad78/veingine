#include "client/render/shadow_view.hpp"
#include "client/assets/assets.hpp"
#include "veingine/graphics/detail/error.hpp"
#include <math.h>

namespace veingine::examples::veinbash {
namespace r3=renderer3d;
static_assert(client_shadow_cascade_limit<=r3::max_shadow_cascades);
r3::ShadowPass *client_shadow_create(const ClientConfig &cfg,const ClientAssets &assets,
    uint32_t max_visible,uint32_t max_skinned,graphics::RenderError *error){
    const auto count=cfg.shadow_cascades.count;
    if((count&&count<2)||count>client_shadow_cascade_limit){
        graphics::detail::render_fail(error,"invalid client shadow cascade count");
        return nullptr;
    }
    return r3::shadow_create(max_visible,int(cfg.shadow_resolution),assets.server,assets.mesh_type,
        assets.texture_type,error,assets.material_type,max_skinned,assets.material_count,count?count:1);
}
bool client_shadow_cascade_view(const ClientConfig &cfg,const r3::View3D &camera,r3::CascadeShadowView *out){
    const auto &source=cfg.shadow_cascades;
    if(!out||source.count<2||source.count>client_shadow_cascade_limit||
       !isfinite(source.caster_extension)||source.caster_extension<0||
       !isfinite(source.margin)||source.margin<0||
       !isfinite(source.transition_fraction)||source.transition_fraction<0||source.transition_fraction>=.5f||
       !isfinite(cfg.shadow_bias)||cfg.shadow_bias<0||cfg.shadow_bias>1||
       !isfinite(camera.near_plane)||camera.near_plane<=0||
       !isfinite(camera.far_plane)||camera.far_plane<=camera.near_plane)return false;
    const double distance=hypot(hypot(double(camera.eye.x)-camera.target.x,
         double(camera.eye.y)-camera.target.y),double(camera.eye.z)-camera.target.z);
    if(!(distance>0)||!isfinite(distance))return false;
    r3::CascadeShadowView result{};
    result.count=source.count;
    result.caster_extension=source.caster_extension;result.margin=source.margin;
    result.bias=cfg.shadow_bias;result.stabilize=source.stabilize;
    result.transition_fraction=source.transition_fraction;
    float previous=camera.near_plane;
    for(uint32_t i=0;i<source.count;++i){
        const double far=distance*source.target_distance_ratios[i];
        if(!isfinite(far)||far<=previous||far>camera.far_plane)return false;
        const float narrowed=float(far);
        if(narrowed<=previous||narrowed>camera.far_plane)return false;
        result.far_depth[i]=previous=narrowed;
    }
    *out=result;
    return true;
}
bool client_shadow_draw(r3::ShadowPass *pass,ecs::EcsWorld *world,const r3::RenderComponents &ids,
    ecs::EcsEntity light,const ClientConfig &cfg,const r3::View3D &camera,
    r3::Vec3 center,float extent,double seconds,const r3::PbrWind *wind,
    r3::DirectionalShadow *out,graphics::RenderError *error){
    if(!out)return graphics::detail::render_fail(error,"missing client shadow destination");
    *out={};
    bool ok{};
    if(cfg.shadow_cascades.count){
        r3::CascadeShadowView cascades{};
        if(!client_shadow_cascade_view(cfg,camera,&cascades)){
            // Invalidate any previous completed atlas through the same engine
            // transaction on a malformed camera/configuration. Never fallback.
            r3::shadow_draw_cascades(pass,world,ids,light,camera,{},error,seconds,wind);
            return graphics::detail::render_fail(error,"client shadow splits outside camera depth range");
        }
        ok=r3::shadow_draw_cascades(pass,world,ids,light,camera,cascades,error,seconds,wind);
    }else{
        const r3::ShadowView legacy{center,extent,extent,cfg.shadow_depth,cfg.shadow_bias,true};
        ok=r3::shadow_draw(pass,world,ids,light,legacy,error,seconds,wind);
    }
    const auto *completed=ok?r3::shadow_result(pass):nullptr;
    if(!completed)return false;
    *out=*completed;out->pcf_radius=cfg.shadow_pcf;
    const auto &plane=cfg.shadow_cascades.receiver_plane;
    if(cfg.shadow_cascades.count&&plane.enabled)
        out->receiver_plane={plane.world_bias,plane.max_correction,true};
    return true;
}
}
