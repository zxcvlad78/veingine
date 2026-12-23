#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/input.hpp"
#include "client/render/render.hpp"
#include "simulation/combat.hpp"
#include "simulation/actors/navigation.hpp"

namespace veingine::examples::veinbash::client {
bool smoke_combat(Client &c,uint64_t step_ns){
    const auto owner=c.match->players[c.local_player].entity,unit=c.selection.count?c.selection.entries[0]:c.diagnostics.first_actor;
    ActorView a_data{};const auto *a=actor(c,unit,&a_data);const auto *start=local(c,unit);if(!a||!start)return false;
    const auto &def=*c.content->actors[a->definition];
    ecs::EcsEntity target{};double nearest=INFINITY;
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &other,const scene::Transform &t){
        if((other.owner == owner)||world_health(c.match->world,e)<=0)return;
        const double d=hypot(double(t.translation.x)-start->translation.x,double(t.translation.z)-start->translation.z);
        if(d<nearest){nearest=d;target=e;}
    });
    const auto *enemy=local(c,target);if(!target.generation||!enemy)return false;
    // A real player can scout unexplored ground; choose a reachable dry
    // cell within sight of a hostile group, not a teleport or visibility grant.
    const auto where=enemy->translation;
    uint32_t current{};if(!map_world_to_cell(c.match->world.map,start->translation.x,start->translation.z,&current))return false;
    auto *flow=flow_create(map_cell_count(c.match->world.map),c.match_config->actors.max_flow_bytes);
    if(!flow)return false;
    const float radius=actor_collision_radius(c.match->world,unit);
    if(!flow_build(flow,c.match->world.map,current,radius)){flow_destroy(flow);return false;}
    uint32_t chosen=UINT32_MAX;uint64_t cost=UINT64_MAX;float gx{},gz{};
    const float vision=prefab_sight(def)*.65f;
    const float min_gap=prefab_attack_reach(def)+radius+map_cell_size(c.match->world.map);
    for(uint32_t cell=0;cell<map_cell_count(c.match->world.map);++cell){
        float x{},z{};uint32_t next{};uint64_t distance{};
        if(!map_cell_center(c.match->world.map,cell,&x,&z))continue;
        const float gap=hypotf(x-where.x,z-where.z);
        if(gap>vision||gap<min_gap||!map_footprint_clear(c.match->world.map,x,z,radius*2,radius*2))continue;
        const auto f=flow_next(flow,c.match->world.map,cell,&next,&distance);
        if((f==FlowStatus::step||f==FlowStatus::reached)&&distance<cost){chosen=cell;cost=distance;gx=x;gz=z;}
    }
    flow_destroy(flow);if(chosen==UINT32_MAX)return false;
    c.cx=gx;c.cz=gz;c.view_valid=camera(c);
    r3::ScreenPoint3D click{};
    if(!c.view_valid||!project_ground(c,gx,gz,&click)||!smoke_click_action(c,HUD_MOVE)||!view_input(c,click.x,click.y,false))return false;
    for(uint64_t i=0;i<120000000000ULL/step_ns;++i){
        if(!smoke_tick(c,step_ns))return false;
        const auto *move=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,unit,c.match->world.movement));
        if(!move)return false;
        if(!move->route.generation&&move->state==MOVE_ARRIVED)break;
        if(move->state==MOVE_NO_PATH||move->state==MOVE_STALE)return false;
    }
    c.cx=where.x;c.cz=where.z;c.view_valid=camera(c);
    ActorView visible_target_data{};const auto *visible_target=actor(c,target,&visible_target_data);const auto *target_position=local(c,target);
    if(!c.view_valid||!visible_target||!target_position||
       !project(c,actor_center(c,*visible_target,*target_position),&click))return false;
    target=pick(c,click.x,click.y,nullptr,true);
    ActorView victim_data{};const auto *victim=actor(c,target,&victim_data);if(!target.generation||!victim)return false;
    const float before=world_health(c.match->world,target);
    if(!smoke_click_action(c,HUD_ATTACK)||!view_input(c,click.x,click.y,false))return false;
    bool struck=false,captured=false;
    for(uint64_t i=0;i<90000000000ULL/step_ns;++i){
        if(!smoke_tick(c,step_ns))return false;
        CombatTask work{};victim=world_body_view(c.match->world,target,&victim_data);if(!victim||!combat_task(c.match->combat,unit,&work))return false;
        if(work.phase==COMBAT_PAUSED)return false;
        if(work.phase==COMBAT_STRIKING&&work.elapsed_ns>=prefab_attack_impact_ns(def)&&c.diagnostics.combat_capture&&!captured){
            const auto *p=local(c,unit),*q=local(c,target);if(!p||!q)return false;
            c.cx=(p->translation.x+q->translation.x)*.5f;c.cz=(p->translation.z+q->translation.z)*.5f;c.height=c.config->min_height;
            captured=draw(&c,nullptr)&&capture(c,c.diagnostics.combat_capture);if(!captured)return false;
        }
        if(world_health(c.match->world,target)<before){struck=world_health(c.match->world,target)==fmaxf(0,before-prefab_attack_damage(def));break;}
    }
    if(!struck||(c.diagnostics.combat_capture&&!captured)||!smoke_click_action(c,HUD_STOP))return false;
    CombatTask stopped{};
    if(combat_task(c.match->combat,unit,&stopped))return false;
    printf("Veinbash input/combat: scout, actual Attack button + hostile click, %.1f->%.1f HP, Stop PASS\n",before,world_health(c.match->world,target));
    return true;
}

// Multiple real workers on one authored source/destination. No diagnostic
// parking/retry/cargo injection; every worker must physically unload at least
// once, and source+carried+warehouse quantities are conserved on every tick.
} // namespace veingine::examples::veinbash::client
