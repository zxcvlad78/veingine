#pragma once
#include "simulation/economy/logistics.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::examples::veinbash {
struct PhysicalGroundWork {
    uint64_t tool_id{},ground_id{},ground_revision{};
    uint32_t primary_slot{inventory_no_item};
    uint64_t pickup_duration{},pickup_recovery{};
    uint64_t pickup_tick{};float pickup_x{},pickup_z{}; // actual retired target, commit tick only
};
struct GroundContactRequest {
    ecs::EcsEntity actor;uint64_t stable_key,tool_id,ground_id,ground_revision,actor_revision,expected_remaining,amount;
    bool pickup;
};
struct RecipeCompletion {
    ecs::EcsEntity building,owner;uint64_t stable_key;uint32_t recipe;
};
struct Logistics {
    World *world;
    Actors *actors;
    const EconomyDefinitions *defs;
    InventoryLedger *stock;
    ecs::EcsEntity *deposits;
    ecs::EcsComponent deposit_index, task, recipe;
    bool sealed,failed;
    uint64_t tick_id;
    ecs::EcsComponent ground_work{UINT32_MAX};
    GroundContactRequest *contacts{};uint32_t contact_count{},contact_capacity{};float ground_reach{};
    RecipeCompletion *recipe_completions{};uint32_t recipe_capacity{};

};
namespace logistics_detail {
template <typename T> const T *get(const Logistics *l, ecs::EcsEntity e, ecs::EcsComponent c) {
    return static_cast<const T *>(ecs::ecs_get_const(l->world->ecs, e, c));
}
template <typename T> T *mut(Logistics *l, ecs::EcsEntity e, ecs::EcsComponent c) {
    return static_cast<T *>(ecs::ecs_get(l->world->ecs, e, c));
}
// Cross-file private operations only. Public gameplay authority remains logistics.hpp.
bool live_owner(const Logistics *,ecs::EcsEntity owner);
bool actor_owned(const Logistics *,ecs::EcsEntity actor,ecs::EcsEntity owner);
const BuildingView *building_owned(const Logistics *,ecs::EcsEntity,ecs::EcsEntity owner,BuildingView *);
bool building_owned(const Logistics *,ecs::EcsEntity,ecs::EcsEntity owner);
LogisticsStatus status(InventoryStatus);
bool deposit_point(const Logistics *,const LogisticsTask &,LogisticsAccess *);
bool building_point(const Logistics *,ecs::EcsEntity owner,ecs::EcsEntity,LogisticsAccess *,const InteractionAccess *work=nullptr);
bool storage_point(const Logistics *,const LogisticsTask &,LogisticsAccess *);
bool source_point(const Logistics *,const LogisticsTask &,LogisticsAccess *);
bool near(const Logistics *,ecs::EcsEntity actor,LogisticsAccess);
bool pending_ground(const Logistics *,const PhysicalGroundWork &,GroundStackView *);
bool ground_near(const Logistics *,ecs::EcsEntity,const GroundStackView &);
LogisticsPhase source_travel(const LogisticsTask &);
LogisticsPhase source_work(const LogisticsTask &);
void pause(LogisticsTask &,LogisticsStatus);
bool stop_owned_route(Logistics *,ecs::EcsEntity actor,const LogisticsTask &);
LogisticsStatus start_route(Logistics *,ecs::EcsEntity actor,LogisticsTask &,bool storage);
void finish_work(Logistics *,ecs::EcsEntity actor,LogisticsTask &,bool storage,bool release);
void tick_release(Logistics *,ecs::EcsEntity actor,LogisticsTask &,uint64_t dt);
inline uint64_t elapsed(uint64_t a,uint64_t b){return b>UINT64_MAX-a?UINT64_MAX:a+b;}
inline uint64_t min(uint64_t a,uint64_t b){return a<b?a:b;}
// Trusted owner-thread completed work contact. Not called by ordinary orders
// until deferred structural pickup phases are implemented.
LogisticsStatus ground_extract_contact(Logistics *,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity deposit,ecs::EcsEntity exact_tool,InventoryEndpoint,uint64_t quantity,uint64_t expected_remaining,
        uint64_t actor_revision,float reach,GroundContactVisible,void *,GroundStackView *);
bool tick_tasks(Logistics *,uint64_t dt);
bool tick_recipes(Logistics *,uint64_t dt);
} // namespace logistics_detail
} // namespace veingine::examples::veinbash
