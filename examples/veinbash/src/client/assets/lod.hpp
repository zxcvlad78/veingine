#pragma once
#include "veingine/renderer3d/lod.hpp"

namespace veingine::examples::veinbash {
struct ClientAssets;
// Authored base identity is distinct from the current selected native level.
// Change to a new binding resets to its base; unchanged valid selection is
// retained without scanning the entire catalog again. Outputs are updated
// together only on success. No structural changes or extra per-entity state.
bool client_retain_lod_mesh(const ClientAssets &,assets::AssetHandle base,renderer3d::MeshLod *,assets::AssetHandle *selected);
// Observe a resolved binding after the LOD pass, with exact generational
// membership; without a LOD component the authored and rendered mesh match.
bool client_lod_matches(const ClientAssets &,const renderer3d::MeshLod *,assets::AssetHandle base,assets::AssetHandle selected);
// Replace an existing presentation mesh without letting the previous LOD set
// or its local bounds survive. Mesh omission removes renderability.
bool client_replace_lod_mesh(const ClientAssets &,ecs::EcsWorld *,ecs::EcsEntity,
                             ecs::EcsComponent mesh_id,ecs::EcsComponent lod_id,
                             assets::AssetHandle mesh,assets::AssetHandle material);
} // namespace veingine::examples::veinbash
