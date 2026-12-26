#pragma once
#include "veingine/animation/rig.hpp"
#include "veingine/assets/read_pass.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::animation {

// POD copies do not retain/release assets. Owner must keep handle retained
// while in use. No actor owns palette memory; the server shares immutable clips.
struct AnimationPlayer {
    assets::AssetHandle rig;
    uint32_t clip{};
    float rate{1};
    double time{};
    Sample sample{};
    uint64_t revision{};
    bool loop{true};
    bool playing{true};
    bool ready{};
};
inline constexpr ecs::EcsComponentDesc animation_player_storage{sizeof(AnimationPlayer),alignof(AnimationPlayer),ecs::ECS_ARCHETYPE};
ecs::EcsStatus animation_register(ecs::EcsWorld *, ecs::EcsComponent *);
// One shared immutable rig lookup for a contiguous group of players, also
// reused when consuming a sampled pose in the same pass.
using RigReadPass=assets::ReadyReadPass<RigData>;
bool animation_read_begin(RigReadPass *,const assets::AssetServer *,assets::AssetTypeId);
bool animation_read_update(RigReadPass *,AnimationPlayer *,double dt);
const RigData *animation_read_rig(RigReadPass *,const AnimationPlayer &);
bool animation_player_update(AnimationPlayer *, const assets::AssetServer *,
                             assets::AssetTypeId, double dt);
// Dense traversal, no pose allocations or structural modifications.
// Unavailable/stale rigs clear readiness. dt must be finite and nonnegative.
bool animation_update(ecs::EcsWorld *, ecs::EcsComponent, const assets::AssetServer *,
                      assets::AssetTypeId, double dt);
// Ready rig of the exact sampled revision. Borrowed until asset mutation.
const RigData *animation_player_rig(const AnimationPlayer &,const assets::AssetServer *,assets::AssetTypeId);
// Borrowed only until asset mutation; call after the player update and do not
// mutate its rig/clip/time/sample before consuming the view.
bool animation_player_palette(const AnimationPlayer &, const assets::AssetServer *,
                              assets::AssetTypeId, PaletteView *);

} // namespace veingine::animation
