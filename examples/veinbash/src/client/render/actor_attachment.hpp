#pragma once
#include "veingine/renderer3d/components.hpp"
namespace veingine::examples::veinbash {
struct ClientAssets;
// Internal common skinned child lifecycle. Only the main owner thread spawns
// or retires entities; mesh/material/pose writes are nonstructural.
bool actor_attachment_spawn(ecs::EcsWorld *,const renderer3d::RenderComponents &,ecs::EcsEntity parent,
                            const renderer3d::MeshRenderer &,const renderer3d::SkinRenderer &,
                            assets::AssetHandle mesh,assets::AssetHandle material,const renderer3d::Bounds3D &,ecs::EcsEntity *);
bool actor_attachment_update(ecs::EcsWorld *,const renderer3d::RenderComponents &,ecs::EcsEntity,
                             assets::AssetHandle mesh,assets::AssetHandle material,const renderer3d::SkinRenderer &,
                             const ClientAssets &,ecs::EcsComponent lod_id);
}
