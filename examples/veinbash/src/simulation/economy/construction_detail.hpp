#pragma once
#include "simulation/economy/construction.hpp"
namespace veingine::examples::veinbash {
struct Construction {
    World *world;
    Actors *actors;
    Logistics *logistics;
    const EconomyDefinitions *defs;
    ecs::EcsComponent task;
    ecs::EcsEntity *completed;
    uint32_t capacity,remaining,site_limit;
};
namespace construction_detail {
bool owns_actor(const Construction *,ecs::EcsEntity owner,ecs::EcsEntity worker);
const BuildingView *owned_site(const Construction *,ecs::EcsEntity owner,ecs::EcsEntity site,BuildingView *);
bool near(const Construction *,ecs::EcsEntity worker,const LogisticsAccess &);
bool logistics_busy(const Construction *,ecs::EcsEntity worker);
bool reserve_completion_capacity(Construction *,uint32_t required);
}
}
