#pragma once
#include "simulation/world/world.hpp"
namespace veingine::examples::veinbash {
// Optional native portable identity index. NetworkIdentity lives in ECS; the
// bounded hash index only accelerates lookup and never authorizes commands.
// IDs are monotonic within an authoritative match, independent of ECS handles.
bool world_identity_create(World &,size_t budget);
void world_identity_destroy(World &);
bool world_identity_enabled(const World &);
// Owner-thread publication protocol: prepare capacity/counter before creating
// entities, validate their zeroed identity components before fallible setup,
// then publish after setup/terrain commit. Setup must not publish other IDs.
bool world_identity_prepare(World &,uint32_t count);
bool world_identity_can_publish(const World &,const ecs::EcsEntity *,uint32_t count);
bool world_identity_publish(World &,const ecs::EcsEntity *,uint32_t count);
uint64_t world_identity(const World &,ecs::EcsEntity);
ecs::EcsEntity world_resolve_identity(const World &,uint64_t);
} // namespace veingine::examples::veinbash
