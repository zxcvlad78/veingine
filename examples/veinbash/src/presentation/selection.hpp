#pragma once
#include "veingine/ecs/types.hpp"
namespace veingine::examples::veinbash {
// Dense ordered selection, indexed membership by generational entity handle.
// Control groups preserve exact handles and never retain authority over units.
struct Selection {
    ecs::EcsEntity *entries{},*groups{};
    uint32_t *slots{},*group_sizes{};
    uint32_t count{},capacity{},index_count{},group_count{};
};
bool selection_create(Selection *,uint32_t capacity,uint32_t entity_capacity,uint32_t group_count);
void selection_destroy(Selection *);
void selection_clear(Selection &);
bool selection_contains(const Selection &,ecs::EcsEntity);
bool selection_add(Selection &,ecs::EcsEntity);
bool selection_remove(Selection &,ecs::EcsEntity);
bool selection_promote(Selection &,ecs::EcsEntity);
void selection_prune(Selection &,bool (*valid)(void *,ecs::EcsEntity),void *);
bool selection_store(Selection &,uint32_t group);
bool selection_recall(Selection &,uint32_t group,bool additive,bool (*valid)(void *,ecs::EcsEntity),void *);
}
