#pragma once
#include "veingine/animation/atlas.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::animation {
// The external owner retains the atlas handle. No per-player heap or borrowed
// pointer. Update after changing authored clip/time/rate, before consuming.
struct AtlasPlayer {
    assets::AssetHandle atlas;
    double time{};
    uint64_t revision{}; // zero means unavailable
    uint32_t clip{},frame{};
    float rate{1};
    bool loop{true},playing{true};
};
inline constexpr ecs::EcsComponentDesc atlas_player_storage{sizeof(AtlasPlayer),alignof(AtlasPlayer),ecs::ECS_ARCHETYPE};
ecs::EcsStatus atlas_register(ecs::EcsWorld *,ecs::EcsComponent *);
bool atlas_component_matches(const ecs::EcsWorld *,ecs::EcsComponent);
bool atlas_player_update(AtlasPlayer *,const assets::AssetServer *,assets::AssetTypeId,double dt);
// Invalid individual assets invalidate that player; failed global arguments
// leave the world untouched. No structural changes or allocation.
bool atlas_update(ecs::EcsWorld *,ecs::EcsComponent,const assets::AssetServer *,assets::AssetTypeId,double dt);
// Exclusive read-phase cache for many players. Begin again after ANY
// AssetServer mutation; never store this in ECS or retain it between passes.
// No asset ownership, allocation, or copied frames. Handles may differ.
struct AtlasReadPass {
    const assets::AssetServer *server{};
    assets::AssetTypeId type{};
    assets::AssetHandle last{};
    const AtlasData *data{};
    uint64_t revision{};
    uint32_t lookups{}; // actual exact-handle resolution attempts
    bool resolved{};
};
bool atlas_read_begin(AtlasReadPass *,const assets::AssetServer *,assets::AssetTypeId);
bool atlas_read_rect(AtlasReadPass *,const AtlasPlayer &,AtlasRect *);
// Copies the actual resident frame UV. A newly published revision requires
// another update even at dt=0. Failed reload leaves old sampling valid.
bool atlas_player_rect(const AtlasPlayer &,const assets::AssetServer *,assets::AssetTypeId,AtlasRect *);
} // namespace veingine::animation
