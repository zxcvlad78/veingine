#pragma once
#include "veingine/renderer3d/lod.hpp"

namespace veingine::examples::veinbash {
struct ClientAssets;
// Replace an existing presentation mesh without letting the previous LOD set
// or its local bounds survive. Mesh omission removes renderability.
bool client_replace_lod_mesh(const ClientAssets &,ecs::EcsWorld *,ecs::EcsEntity,
                             ecs::EcsComponent mesh_id,ecs::EcsComponent lod_id,
                             assets::AssetHandle mesh,assets::AssetHandle material);
} // namespace veingine::examples::veinbash
