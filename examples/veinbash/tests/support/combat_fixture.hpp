#pragma once
#include "finite_supply.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/actors/navigation.hpp"
#include "veingine/ecsdb/database.hpp"
#include <string.h>
namespace veinbash_test {
// Shared native command-driven combat setup for independent authority and
// actual SDL rendering regressions. Never edits Health or positions directly.
inline e::EcsEntity subject(const v::MatchRuntime &m,const char *prefab,uint32_t player){
    for(uint32_t i=0;i<m.initial_count;++i){const auto actor=m.initial_entities[i];v::ActorView av{};
        if(v::world_actor_view(m.world,actor,&av)&&av.owner==m.players[player].entity&&
           !strcmp(m.world.content->actors[av.definition]->id,prefab))return actor;}
    return {};
}
inline bool order(v::MatchRuntime &m,e::EcsEntity actor,v::OrderCommand cmd){
    const auto owner=v::world_owner(m.world,actor);const auto result=v::match_issue(&m,owner,&actor,1,cmd,false);
    return result.status==v::ORDER_OK&&result.accepted==1;
}
inline bool scout(v::MatchRuntime &m,e::EcsEntity actor,e::EcsEntity target){
    const auto *a=position(m.world,actor),*b=position(m.world,target);if(!a||!b)return false;
    const auto where=b->translation;uint32_t start{};
    if(!v::map_world_to_cell(m.world.map,a->translation.x,a->translation.z,&start))return false;
    const float radius=v::actor_collision_radius(m.world,actor);
    auto *flow=v::flow_create(v::map_cell_count(m.world.map),16u<<20);
    if(!flow||!v::flow_build(flow,m.world.map,start,radius)){v::flow_destroy(flow);return false;}
    const auto *p=v::world_prefab(m.world,actor);if(!p){v::flow_destroy(flow);return false;}
    const float vision=v::prefab_sight(*p)*.65f,gap_min=v::prefab_attack_reach(*p)+radius+v::map_cell_size(m.world.map);
    uint64_t best=UINT64_MAX;float gx{},gz{};
    for(uint32_t cell=0;cell<v::map_cell_count(m.world.map);++cell){
        float x{},z{};uint32_t next{};uint64_t distance{};
        if(!v::map_cell_center(m.world.map,cell,&x,&z))continue;
        const float gap=hypotf(x-where.x,z-where.z);
        if(gap>vision||gap<gap_min||!v::map_footprint_clear(m.world.map,x,z,radius*2,radius*2))continue;
        const auto status=v::flow_next(flow,m.world.map,cell,&next,&distance);
        if((status==v::FlowStatus::step||status==v::FlowStatus::reached)&&distance<best){best=distance;gx=x;gz=z;}
    }
    v::flow_destroy(flow);if(best==UINT64_MAX||!order(m,actor,{v::ORDER_MOVE,{},{},{},gx,gz}))return false;
    for(uint64_t i=0;i<120000000000ULL/m.step_ns;++i){
        if(!v::match_tick(&m))return false;
        const auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(m.world.ecs,actor,m.world.movement));
        if(!move)return false;
        if(!move->route.generation&&move->state==v::MOVE_ARRIVED)return true;
        if(move->state==v::MOVE_NO_PATH||move->state==v::MOVE_STALE)return false;
    }
    return false;
}
inline bool strike(v::MatchRuntime &m,e::EcsEntity attacker,e::EcsEntity target,bool impaired,bool new_wound=true){
    const float hp=v::world_health(m.world,target);const double initial=v::anatomy_attack_scale(m.world,target);
    const double factor=v::anatomy_attack_scale(m.world,attacker);const auto *attack=v::world_attack(m.world,attacker);
    if(!attack||!(factor>0)||((factor<1)!=impaired)||!order(m,attacker,{v::ORDER_ATTACK,{},target}))return false;
    const double expected=attack->damage*factor;
    for(uint64_t i=0;i<90000000000ULL/m.step_ns;++i){
        if(!v::match_tick(&m))return false;
        v::CombatTask work{};if(!v::combat_task(m.combat,attacker,&work)||work.phase==v::COMBAT_PAUSED)return false;
        const float after=v::world_health(m.world,target);
        if(after<hp){
            const double local=v::anatomy_attack_scale(m.world,target);
            const bool ok=work.committed_hits==1&&fabs(double(hp-after)-expected)<1e-4&&(new_wound?local<initial:local<=initial)&&local>=0;
            printf("Scarred impact: %s -> %s : vitality %.3f -> %.3f, attack factor %.5f, regional function %.5f -> %.5f\n",
                v::prefab_name(*v::world_prefab(m.world,attacker)),v::prefab_name(*v::world_prefab(m.world,target)),
                double(hp),double(after),factor,initial,local);
            return ok&&order(m,attacker,{v::ORDER_STOP});
        }
    }
    return false;
}
inline bool reach_storage(v::MatchRuntime &m,e::EcsEntity actor,e::EcsEntity hq){
    const auto owner=v::world_owner(m.world,actor);
    if(!order(m,actor,{v::ORDER_STORAGE_MOVE,{},hq}))return false;
    for(uint64_t t=0;t<120000000000ULL/m.step_ns;++t){
        if(!v::match_tick(&m))return false;
        v::OrderView view{};if(!v::orders_view(m.orders,actor,&view))return false;
        if(!view.active&&!view.pending)return view.last==v::ORDER_COMPLETED&&v::match_can_change_equipment(m,owner,actor);
    }
    return false;
}
inline float region_condition(const v::World &w,e::EcsEntity actor,const char *field,const char *schema="scarred.human"){
    const auto *binding=veingine::ecsdb::database_find(w.prefab_database,schema);
    const auto *payload=binding?e::ecs_get_const(w.ecs,actor,binding->component):nullptr;
    if(!payload)return NAN;
    for(uint32_t i=0;i<binding->schema->property_count;++i){
        const auto &p=binding->schema->properties[i];
        if(!strcmp(p.key,field)){float value;memcpy(&value,static_cast<const uint8_t *>(payload)+p.offset,sizeof(value));return value;}
    }
    return NAN;
}
}
