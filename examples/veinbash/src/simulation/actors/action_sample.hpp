#pragma once
#include "simulation/economy/inventory.hpp"
#include <stdint.h>
namespace veingine::examples::veinbash {
struct World;struct MatchRuntime;struct EconomyDefinitions;struct Logistics;struct Combat;struct Construction;struct Orders;
enum ActorActionKind : uint32_t {ACTOR_ACTION_IDLE,ACTOR_ACTION_CONSTRUCT,ACTOR_ACTION_EXTRACT,ACTOR_ACTION_PICKUP,ACTOR_ACTION_DROP,ACTOR_ACTION_STRIKE};
enum ActorActionFlag : uint32_t {ACTOR_ACTION_REPEATED=1u,ACTOR_ACTION_COMMITTED=2u};
// Presentation only. No target identity/coordinate, inventory amount, private
// order queue, or task authorization. Phase is normalized native elapsed work;
// unit facing is a visible pose direction, not a target location.
struct ActorActionSample {
    ActorActionKind kind{ACTOR_ACTION_IDLE};
    uint32_t tool{inventory_no_item},cargo{inventory_no_item},flags{};
    float phase{},face_x{},face_z{};
};
bool actor_action_sample_valid(const ActorActionSample &);
// Target and extraction-active are local observations used by the shared clip
// mapper only; never included in the projection.
struct ActorActionObservation {ActorActionSample sample;ecs::EcsEntity target;bool extracting{};};
// A local presentation may consume pre-queue native observations; a server
// passes null and samples actual current native tasks only for projected actors.
// Construction site must be an actual working assignment (or pre-queue frame).
bool actor_action_observe(const World &,ecs::EcsEntity actor,ecs::EcsEntity construction_site,
                          const Logistics *,const EconomyDefinitions *,const Combat *,const MatchRuntime *observation,
                          ActorActionObservation *);
// Lookup actual construction order target in O(1), then verify working task,
// rather than scanning every site for each projected actor.
ecs::EcsEntity actor_action_construction(const Orders *,const Construction *,ecs::EcsEntity actor);
}
