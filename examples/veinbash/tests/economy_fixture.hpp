#pragma once
#include "content/economy_content.hpp"
namespace veinbash_test {
// Bounded native fixture authoring; capacity/access borrow actual prefab
// component payloads. Runtime category views point at the same record.
template<size_t N,size_t A,size_t B> bool economy_fixture(const veingine::examples::veinbash::Content &c,
    veingine::examples::veinbash::EconomyDefinitions &d,veingine::examples::veinbash::EconomyPrefab (&records)[N],
    const veingine::examples::veinbash::EconomyPrefab *(&actors)[A],const veingine::examples::veinbash::EconomyPrefab *(&buildings)[B]){
    using namespace veingine::examples::veinbash;
    if(c.prefab_count>N||c.actor_count>A||c.building_count>B)return false;
    for(uint32_t i=0;i<c.prefab_count;++i){records[i]={};records[i].capacity=prefab_inventory_capacity(c.prefabs[i]);records[i].access=prefab_interaction_access(c.prefabs[i]);}
    for(uint32_t i=0;i<c.actor_count;++i)actors[i]=records+(c.actors[i]-c.prefabs);
    for(uint32_t i=0;i<c.building_count;++i)buildings[i]=records+(c.buildings[i]-c.prefabs);
    d.content=&c;d.prefabs=records;d.prefab_count=c.prefab_count;d.actors=actors;d.actor_count=c.actor_count;d.buildings=buildings;d.building_count=c.building_count;
    return true;
}
}
