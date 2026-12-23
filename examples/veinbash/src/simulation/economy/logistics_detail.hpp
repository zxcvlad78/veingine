#pragma once
#include "simulation/economy/logistics.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::examples::veinbash {
struct Logistics {
    World *world;
    Actors *actors;
    const EconomyDefinitions *defs;
    InventoryLedger *stock;
    ecs::EcsEntity *deposits;
    ecs::EcsComponent deposit_index, task, recipe;
    bool sealed,failed;
    uint64_t tick_id;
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
bool building_point(const Logistics *,ecs::EcsEntity owner,ecs::EcsEntity,LogisticsAccess *);
bool storage_point(const Logistics *,const LogisticsTask &,LogisticsAccess *);
bool source_point(const Logistics *,const LogisticsTask &,LogisticsAccess *);
bool near(const Logistics *,ecs::EcsEntity actor,LogisticsAccess);
LogisticsPhase source_travel(const LogisticsTask &);
LogisticsPhase source_work(const LogisticsTask &);
void pause(LogisticsTask &,LogisticsStatus);
bool stop_owned_route(Logistics *,ecs::EcsEntity actor,const LogisticsTask &);
LogisticsStatus start_route(Logistics *,ecs::EcsEntity actor,LogisticsTask &,bool storage);
void finish_work(Logistics *,ecs::EcsEntity actor,LogisticsTask &,bool storage,bool release);
void tick_release(Logistics *,ecs::EcsEntity actor,LogisticsTask &,uint64_t dt);
inline uint64_t elapsed(uint64_t a,uint64_t b){return b>UINT64_MAX-a?UINT64_MAX:a+b;}
inline uint64_t min(uint64_t a,uint64_t b){return a<b?a:b;}
bool tick_tasks(Logistics *,uint64_t dt);
bool tick_recipes(Logistics *,uint64_t dt);
} // namespace logistics_detail
} // namespace veingine::examples::veinbash
