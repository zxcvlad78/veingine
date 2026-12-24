#pragma once
#include "client/render/actor_visuals.hpp"
namespace veingine::examples::veinbash {
// Only actors that actually author sections own this sparse list. Children
// exist only for current visible geometry; no copy of biological state.
struct ActorRegionParts {ecs::EcsEntity head{};uint32_t count{};};
struct ActorRegionChild {ecs::EcsEntity next{};uint32_t section{};bool lod{};};
bool actor_regions_attach(ecs::EcsWorld *,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                          const ClientAssets &,const ActorSkinAsset &,ecs::EcsEntity proxy,ecs::EcsEntity body,const ActorVisualRead &);
bool actor_regions_update(ecs::EcsWorld *,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                          const ClientAssets &,const ActorSkinAsset &,ecs::EcsEntity proxy,const renderer3d::SkinRenderer &,const ActorVisualRead &,bool *dirty);
bool actor_regions_reconcile(ecs::EcsWorld *,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                             const ClientAssets &,const ActorSkinAsset &,ecs::EcsEntity proxy,ecs::EcsEntity body,const ActorVisualRead &);
bool actor_regions_detach(ecs::EcsWorld *,const ActorVisualComponents &,ecs::EcsEntity proxy);
bool actor_regions_parts(const ecs::EcsWorld *,const ActorVisualComponents &,ecs::EcsEntity proxy,
                         ecs::EcsEntity *out,uint32_t capacity,uint32_t *count);
}
