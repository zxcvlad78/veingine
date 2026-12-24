#pragma once
#include "simulation/economy/recruitment.hpp"
namespace veingine::examples::veinbash {
struct Recruitment {
    World *world;
    Actors *actors;
    Logistics *logistics;
    const EconomyDefinitions *defs;
    ecs::EcsComponent task;
    ecs::EcsEntity *ready;
    uint32_t capacity;
};
namespace recruitment_detail {
const BuildingView *owned(const Recruitment *,ecs::EcsEntity owner,ecs::EcsEntity building,BuildingView *);
bool reserve_capacity(Recruitment *,uint32_t required);
}
}
