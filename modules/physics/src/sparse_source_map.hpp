#pragma once
#include "body_cache.hpp"
#include <string.h>
namespace veingine::physics::detail {
template<class State,class Row>const Row *map_row(const State &s,const Row *rows,ecs::EcsEntity ent){
    for(uint32_t pos=slot_home(s,ent.index);s.map[pos];pos=(pos+1)&(s.map_size-1)){
        const auto &row=rows[s.map[pos]-1];if(row.entity==ent)return &row;
    }
    return nullptr;
}
template<class State,class Row>void rebuild_map(State &s,const Row *rows,uint32_t count){
    memset(s.map,0,size_t(s.map_size)*sizeof(uint32_t));
    for(uint32_t i=0;i<count;++i){
        uint32_t pos=slot_home(s,rows[i].entity.index);
        while(s.map[pos])pos=(pos+1)&(s.map_size-1);
        s.map[pos]=i+1;
    }
}
}
