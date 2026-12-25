#pragma once
#include "client/assets/assets.hpp"
#include "simulation/world/world.hpp"
#include "presentation/world.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/combat.hpp"
#include "simulation/actors/action_sample.hpp"
#include "veingine/renderer3d/components.hpp"
namespace veingine::examples::veinbash {
struct MatchRuntime;
// The authority is read-only. Actor render state belongs to PresentationWorld.
// Rig/pose resources are shared immutable AssetServer leases.
struct ActorVisualComponents {
    ecs::EcsComponent animation,state,wearable,actor;ecs::EcsComponent lod{UINT32_MAX};
    ecs::EcsComponent regions{},region_child{};
    // Borrowed existing actor scratch; owner-thread only, reused after
    // recruitment and never while a query is structurally mutated.
    ecs::EcsEntity *region_dirty{};uint32_t region_dirty_capacity{};
};
// Rigid actors render on the root; skinned actors use a client-only child.
ecs::EcsEntity actor_visual_body(const PresentationWorld &,const ActorVisualComponents &,ecs::EcsEntity actor);
ecs::EcsEntity actor_visual_body_proxy(const ecs::EcsWorld *,const ActorVisualComponents &,ecs::EcsEntity proxy);
// Actual shared rig definition of the live presentation proxy (rigid actors
// without a skin return null). No search by unit or equipment names.
const ActorSkinAsset *actor_visual_skin_proxy(const ecs::EcsWorld *,const ActorVisualComponents &,const ClientAssets &,ecs::EcsEntity proxy);
// Maximum presentation entity cost per body: root plus rig/attachment children.
uint32_t actor_visual_world_capacity(const ClientAssets &);
// Borrowed attachment entity handles for a portrait/additional render pass.
// Output includes hidden equipment/cargo/wearables; visibility controls submission.
// Count-only query: out=nullptr, capacity=0. No fixed human slot count.
bool actor_visual_parts(const PresentationWorld &,const ActorVisualComponents &,ecs::EcsEntity actor,
                        ecs::EcsEntity *out,uint32_t capacity,uint32_t *count);
bool actor_visual_parts_proxy(const ecs::EcsWorld *,const ActorVisualComponents &,ecs::EcsEntity proxy,
                              ecs::EcsEntity *out,uint32_t capacity,uint32_t *count);
// Worst-case rendered parts of one portrait subject, including its body.
uint32_t actor_visual_capacity(const ClientAssets &);
// World color and shadow share one bounded skin scratch limit. Includes all
// authored live+retained bodies, not only active locomotion. Zero is valid
// for rigid-only assets. Failure leaves output unchanged.
bool actor_visual_skinned_capacity(const ClientAssets &,const ActorRuntimeConfig &,uint32_t presentation_limit,uint32_t *);
// Exact authored walk contact crossings observed during last visual update.
// False only for actors without an authored rig (distance fallback may be used).
bool actor_visual_footfalls(const PresentationWorld &,const ActorVisualComponents &,ecs::EcsEntity actor,uint32_t *count);
bool actor_visual_register(PresentationWorld &,ActorVisualComponents *,ecs::EcsComponent lod=UINT32_MAX);
// The same rig/attachment renderer accepts a local ledger or a validated
// visible network projection. The reader exposes only the item's authored
// resource in one actual slot; false means invalid, empty is inventory_no_item.
using ActorVisualSlotRead=bool (*)(void *,uint32_t slot,uint32_t *resource);
using ActorVisualRegionRead=bool (*)(void *,AnatomyRegionRef,AnatomyRegionState *);
struct ActorVisualRead {void *context;ActorVisualSlotRead slot;const CargoMeshAsset *cargo{};ActorVisualRegionRead region{};};
bool actor_visual_register_proxy(ecs::EcsWorld *,ActorVisualComponents *,ecs::EcsComponent lod=UINT32_MAX);
bool actor_visual_attach_proxy(ecs::EcsWorld *,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                               const ClientAssets &,ecs::EcsEntity proxy,uint32_t definition,uint64_t appearance_code,
                               const scene::Transform &root,const renderer3d::MeshRenderer &,const ActorVisualRead &,bool include_cargo,bool corpse=false);
struct ActorVisualStats {uint32_t wearables,cosmetics,frame_a,frame_b,clip;float mix;bool walking,cargo;};
bool actor_visual_proxy_stats(ecs::EcsWorld *,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                              const ClientAssets &,ecs::EcsEntity,const ActorVisualRead &,ActorVisualStats *);
bool actor_visual_detach_proxy(ecs::EcsWorld *,const ActorVisualComponents &,ecs::EcsEntity proxy);
// Authoritative stationary work/attack may arrive while a remote presentation
// correction is still moving the root. Preserve the smooth position, but use
// the shared actual work pose rather than inventing locomotion from correction.
// A pending owned Move/Stop prediction remains eligible for normal gait.
bool actor_visual_update_proxy(ecs::EcsWorld *,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                               const ClientAssets &,ecs::EcsEntity proxy,const scene::Transform &root,double dt,const ActorVisualRead &,const ActorActionSample &action={},bool authoritative_stationary=false);

// Drop derived child entities before unbinding the retired root proxy.
bool actor_visual_detach(PresentationWorld &,const ActorVisualComponents &,ecs::EcsEntity proxy);
bool actor_visual_attach(PresentationWorld &,const World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                         const ClientAssets &,InventoryLedger *,ecs::EcsEntity actor,const renderer3d::MeshRenderer &);
const CargoMeshAsset *actor_visual_cargo_asset(const ActorSkinAsset &,uint32_t resource);
const WearableMeshAsset *actor_equipped_work_visual(const ActorSkinAsset &,const InventoryLedger *,ecs::EcsEntity,uint32_t resource);
bool actor_visual_equipment_matches(PresentationWorld &,const World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                                    const ClientAssets &,InventoryLedger *,ecs::EcsEntity,bool *visible);
bool actor_visual_cargo_matches(PresentationWorld &,const World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                                const ClientAssets &,InventoryLedger *,ecs::EcsEntity,bool *visible,uint32_t *resource);
bool actor_visual_update(PresentationWorld &,const World &,const renderer3d::RenderComponents &,const ActorVisualComponents &,
                         const ClientAssets &,InventoryLedger *,double dt,const Logistics *logistics=nullptr,
                         const EconomyDefinitions *economy=nullptr,const Construction *construction=nullptr,
                         const ecs::EcsEntity *sites=nullptr,uint32_t site_count=0,const Combat *combat=nullptr,const MatchRuntime *match=nullptr);
}
