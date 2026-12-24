#pragma once
#include "simulation/match/match.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <stdio.h>
namespace veinbash_test {
namespace v=veingine::examples::veinbash;namespace e=veingine::ecs;
// Actual finite-deposit delivery and physical access relocation, shared by
// authored gameplay regression fixtures (no stock injection or teleport).
inline const veingine::scene::Transform *position(const v::World &w,e::EcsEntity actor){
    return static_cast<const veingine::scene::Transform *>(e::ecs_get_const(w.ecs,actor,w.scene.local));
}
inline bool collect(v::MatchRuntime &m,e::EcsEntity owner,e::EcsEntity hq,v::ResourceAmount term,e::EcsEntity *worker){
    auto *stock=v::logistics_inventory(m.logistics);uint64_t before{};
    if(!v::inventory_quantity(stock,hq,term.resource,&before)||before>=term.quantity)return false;
    float best=INFINITY;uint32_t deposit=UINT32_MAX;const auto *home=position(m.world,hq);if(!home)return false;
    for(uint32_t i=0;i<m.initial_count;++i){
        auto actor=m.initial_entities[i];v::ActorView av{};const auto *p=position(m.world,actor);
        if(!p||!v::world_actor_view(m.world,actor,&av)||av.owner!=owner)continue;
        for(uint32_t j=0;j<m.economy.deposit_count;++j){
            const auto &def=m.economy.deposits[j];uint64_t left{};v::LogisticsAccess access{};
            if(def.resource!=term.resource||(def.required_tool!=v::inventory_no_tool&&!v::inventory_has_equipped(stock,actor,def.required_tool))||
               !v::inventory_deposit_remaining(stock,v::logistics_deposit_entity(m.logistics,j),&left)||left<term.quantity-before||
               !v::logistics_deposit_access(m.logistics,j,&access))continue;
            const float distance=hypotf(p->translation.x-access.x,p->translation.z-access.z)+
                hypotf(home->translation.x-access.x,home->translation.z-access.z);
            if(distance<best){best=distance;*worker=actor;deposit=j;}
        }
    }
    if(deposit==UINT32_MAX){fprintf(stderr,"No eligible finite deposit for resource %u, need %llu\n",term.resource,(unsigned long long)term.quantity);return false;}
    auto target=v::logistics_deposit_entity(m.logistics,deposit);
    const auto assigned=v::logistics_assign(m.logistics,owner,*worker,target,hq);if(assigned!=v::LOGISTICS_OK){fprintf(stderr,"Gather assignment rejected %u, resource %u, deposit %u\n",unsigned(assigned),term.resource,deposit);return false;}
    uint64_t have{},left_before{},left_after{};if(!v::inventory_deposit_remaining(stock,target,&left_before))return false;
    for(uint64_t j=0;j<180000000000ULL/m.step_ns;++j){
        if(!v::match_tick(&m)||!v::inventory_quantity(stock,hq,term.resource,&have))return false;
        if(have>=term.quantity){
            if(!v::inventory_deposit_remaining(stock,target,&left_after)||left_after>=left_before||
                v::logistics_cancel(m.logistics,owner,*worker)!=v::LOGISTICS_OK)return false;
            printf("Gathered %llu %s from finite deposit, stock %llu\n",(unsigned long long)(left_before-left_after),
                v::prefab_name(*m.economy.content->resources[term.resource]),(unsigned long long)have);
            return true;
        }
        v::LogisticsTask t{};if(!v::logistics_task(m.logistics,*worker,&t)||t.phase==v::LOGISTICS_PAUSED){fprintf(stderr,"Gather paused resource %u, status %u\n",term.resource,unsigned(t.status));return false;}
    }
    return false;
}
inline bool clear_access(v::MatchRuntime &m,e::EcsEntity owner,e::EcsEntity hq,e::EcsEntity worker){
    v::LogisticsAccess access{};if(!v::logistics_building_access(m.logistics,owner,hq,&access))return false;
    const float r=v::actor_collision_radius(m.world,worker),cell=v::map_cell_size(m.world.map);
    for(int ring=1;ring<=4;++ring)for(int dz=-ring;dz<=ring;++dz)for(int dx=-ring;dx<=ring;++dx){
        if(dx!=-ring&&dx!=ring&&dz!=-ring&&dz!=ring)continue;
        const float x=access.x+dx*cell,z=access.z+dz*cell;
        if(hypotf(x-access.x,z-access.z)<access.range+2*r||!v::map_footprint_clear(m.world.map,x,z,2*r,2*r))continue;
        if(v::actors_move(m.actors,owner,&worker,1,x,z)!=v::ACTORS_OK)continue;
        for(uint64_t t=0;t<15000000000ULL/m.step_ns;++t){
            if(!v::match_tick(&m))return false;
            auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(m.world.ecs,worker,m.world.movement));
            if(move&&move->state==v::MOVE_ARRIVED){v::actors_stop(m.actors,owner,&worker,1);return true;}
            if(!move||move->state==v::MOVE_BLOCKED||move->state==v::MOVE_NO_PATH)break;
        }
    }
    return false;
}
}
