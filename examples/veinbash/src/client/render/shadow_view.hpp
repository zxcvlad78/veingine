#pragma once
#include "content/client_config.hpp"
#include "veingine/renderer3d/shadow.hpp"
namespace veingine::examples::veinbash {
struct ClientAssets;
// Same authored shadow policy for local and replicated presentation. Legacy
// callers retain their existing volume; cascades use only the actual camera.
renderer3d::ShadowPass *client_shadow_create(const ClientConfig &,const ClientAssets &,
    uint32_t max_visible,uint32_t max_skinned,graphics::RenderError *);
bool client_shadow_cascade_view(const ClientConfig &,const renderer3d::View3D &,renderer3d::CascadeShadowView *);
bool client_shadow_draw(renderer3d::ShadowPass *,ecs::EcsWorld *,const renderer3d::RenderComponents &,
    ecs::EcsEntity light,const ClientConfig &,const renderer3d::View3D &,
    renderer3d::Vec3 legacy_center,float legacy_extent,double seconds,const renderer3d::PbrWind *,
    renderer3d::DirectionalShadow *,graphics::RenderError *);
}
