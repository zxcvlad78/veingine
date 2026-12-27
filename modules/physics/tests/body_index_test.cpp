#include "../src/world_internal.hpp"
#include "../src/world2d_internal.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace p=veingine::physics;
namespace d=veingine::physics::detail;
namespace e=veingine::ecs;
namespace {
void require(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Physics body index: %s\n",label);exit(1);}
}
uint32_t next(uint32_t &seed){
    seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;
}
template<class W,class Slot>
uint64_t churn(uint32_t body_capacity,uint32_t entity_capacity,uint32_t expected_size,bool direct){
    const auto layout=d::slot_map_layout(body_capacity,entity_capacity);
    require(layout.size==expected_size&&layout.direct==direct,"adaptive layout boundary");
    W w{};w.map_size=layout.size;w.direct_map=layout.direct;
    w.map=static_cast<uint32_t *>(calloc(layout.size,sizeof(uint32_t)));
    w.active=static_cast<uint32_t *>(calloc(body_capacity,sizeof(uint32_t)));
    w.slots=static_cast<Slot *>(calloc(body_capacity,sizeof(Slot)));
    auto *oracle=static_cast<uint32_t *>(calloc(entity_capacity,sizeof(uint32_t)));
    auto *generations=static_cast<uint32_t *>(calloc(entity_capacity,sizeof(uint32_t)));
    require(w.map&&w.active&&w.slots&&oracle&&generations,"bounded fixture allocation");
    d::slot_free_list(w,body_capacity);
    uint32_t seed=0x5c971e39u,mutations=0;uint64_t comparisons=0;
    auto compare=[&](uint32_t index){
        const e::EcsEntity ent{index,generations[index]};
        require(d::slot_lookup(w,ent)==(oracle[index]?oracle[index]-1:d::none),"exact oracle slot and generation");
        require(d::slot_lookup(w,{index,generations[index]+1})==d::none,"stale generation absent");
        comparisons+=2;
    };
    auto verify=[&](){
        uint32_t count=0;
        for(uint32_t index=0;index<entity_capacity;++index){compare(index);count+=oracle[index]!=0;}
        require(count==w.count,"exact live count");
        for(uint32_t i=0;i<w.count;++i){
            const auto slot=w.active[i];require(slot<body_capacity,"dense slot in bounds");const auto &s=w.slots[slot];
            require(s.dense==i&&s.entity.index<entity_capacity&&oracle[s.entity.index]==slot+1,"dense active swap and map consistency");
        }
        require(d::slot_lookup(w,{entity_capacity,1})==d::none&&d::slot_lookup(w,{UINT32_MAX,1})==d::none,"out-of-domain index absent");
        comparisons+=2;
    };
    constexpr uint32_t operations=100000;
    for(uint32_t i=0;i<operations;++i){
        if(w.count&&(w.count==body_capacity||(next(seed)&1))){
            const auto slot=w.active[next(seed)%w.count];const auto old=w.slots[slot].entity;
            require(oracle[old.index]==slot+1,"remove exact oracle slot");
            d::slot_unlink(w,slot);oracle[old.index]=0;++mutations;compare(old.index);
        }else{
            const uint32_t index=next(seed)%entity_capacity;
            if(!oracle[index]){
                const auto slot=w.free_head;require(slot<body_capacity,"live free slot");
                ++generations[index];d::slot_link(w,slot,{index,generations[index]});
                oracle[index]=slot+1;++mutations;compare(index);
            }
        }
        compare(next(seed)%entity_capacity);
        if(i%1000==0)verify();
    }
    require(mutations>operations/2,"substantial actual insert/remove workload");
    while(w.count){
        const auto slot=w.active[w.count-1];const auto ent=w.slots[slot].entity;
        d::slot_unlink(w,slot);oracle[ent.index]=0;
    }
    verify();
    for(uint32_t i=0;i<w.map_size;++i)require(w.map[i]==0,"empty map has no stale entries");
    uint32_t free_count=0;
    for(auto slot=w.free_head;slot!=d::none;slot=w.slots[slot].next_free){
        require(slot<body_capacity&&++free_count<=body_capacity,"bounded free list without cycle");
    }
    require(free_count==body_capacity,"all native slots reclaimed");
    free(generations);free(oracle);free(w.slots);free(w.active);free(w.map);
    return comparisons;
}
template<class W,class Slot>
uint64_t verify_dimension(){
    return churn<W,Slot>(5,9,9,true)+churn<W,Slot>(5,16,16,true)+
        churn<W,Slot>(5,128,16,false)+churn<W,Slot>(1000,1023,1023,true)+
        churn<W,Slot>(1000,8193,2048,false);
}
}
int main(){
    const auto a=verify_dimension<p::PhysicsWorld,d::Slot>();
    const auto b=verify_dimension<p::PhysicsWorld2D,d::Slot2D>();
    require(a==b,"same generational behavior in both dimensions");
    printf("Adaptive actual slot cache: 1000000 operations, %llu exact lookups across both dimensions PASS\n",
           (unsigned long long)(a+b));
}
