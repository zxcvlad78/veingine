#pragma once
#include "client/assets/assets.hpp"
#include "simulation/world/world.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/combat.hpp"
#include "veingine/renderer3d/components.hpp"
namespace veingine::examples::veinbash {
struct MatchRuntime;
// Client-only presentation, on the same actor ECS and authoritative inventory.
// Rig/pose resources are shared immutable AssetServer leases.
struct ActorVisualComponents {ecs::EcsComponent animation,state,wearable;ecs::EcsComponent lod{UINT32_MAX};};
// Rigid actors render on the root; skinned actors use a client-only child.
ecs::EcsEntity actor_visual_body(const World &,const ActorVisualComponents &,ecs::EcsEntity actor);
// Adds only the maximum extra body-child entity cost, not a render slot.
uint32_t actor_visual_world_capacity(const ClientAssets &);
// Borrowed attachment entity handles for a portrait/additional render pass.
// Output includes hidden equipment/cargo/wearables; visibility controls submission.
// Count-only query: out=nullptr, capacity=0. No fixed human slot count.
bool actor_visual_parts(const World &,const ActorVisualComponents &,ecs::EcsEntity actor,
                        ecs::EcsEntity *out,uint32_t capacity,uint32_t *count);
// Worst-case per-actor entity count, includes visible body. Shared by world and portrait.
uint32_t actor_visual_capacity(const ClientAssets &);
// Exact authored walk contact crossings observed during last visual update.
// False only for actors without an authored rig (distance fallback may be used).
bool actor_visual_footfalls(const World &,const ActorVisualComponents &,ecs::EcsEntity actor,uint32_t *count);
bool actor_visual_register(World &,ActorVisualComponents *,ecs::EcsComponent lod=UINT32_MAX);
bool actor_visual_attach(World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                         const ClientAssets &,InventoryLedger *,ecs::EcsEntity actor,const renderer3d::MeshRenderer &);
bool actor_visual_equipment_matches(World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                                    const ClientAssets &,InventoryLedger *,ecs::EcsEntity,bool *visible);
bool actor_visual_cargo_matches(World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                                const ClientAssets &,InventoryLedger *,ecs::EcsEntity,bool *visible,uint32_t *resource);
bool actor_visual_update(World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                         const ClientAssets &,InventoryLedger *,double dt,const Logistics *logistics=nullptr,
                         const EconomyDefinitions *economy=nullptr,const Construction *construction=nullptr,
                         const ecs::EcsEntity *sites=nullptr,uint32_t site_count=0,const Combat *combat=nullptr,const MatchRuntime *match=nullptr);
}
