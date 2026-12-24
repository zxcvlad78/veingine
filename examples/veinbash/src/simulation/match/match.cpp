#include "simulation/actors/mobility.hpp"
#include "simulation/match/match.hpp"
#include "simulation/match/match_checkpoint.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/surface/stain_runtime.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
namespace veingine::examples::veinbash {
namespace {
void say(char *error,size_t capacity,const char *text){if(error&&capacity)snprintf(error,capacity,"%s",text);}
template<typename T>const T *get(const MatchRuntime &m,ecs::EcsEntity e,ecs::EcsComponent c){return static_cast<const T *>(ecs::ecs_get_const(m.world.ecs,e,c));}
float sight(const MatchRuntime &m){const auto *sample=environment_sample(m.environment);return sample?sample->tone.sight:1.f;}
PlacementStatus placement(const MatchRuntime &m,ecs::EcsEntity owner,uint32_t definition,float x,float z,bool hq,bool visible){
    uint32_t player{};
    if(m.failed||m.restoring||!match_player_index(m,owner,&player)||definition>=m.economy.building_count)return PLACEMENT_INVALID;
    if(hq&&definition!=m.players[player].start->building)return PLACEMENT_INVALID;
    if(visible&&!match_visible(m,owner,x,z))return PLACEMENT_UNSEEN;
    if(!hq&&!construction_remaining(m.construction))return PLACEMENT_LIMIT;
    const auto checked=hq?world_check_headquarters_placement(&m.world,owner,x,z):world_check_building_placement(&m.world,owner,definition,x,z);
    if(checked!=PLACEMENT_OK)return checked;
    return logistics_storage_placement_clear(m.logistics,definition,x,z)?PLACEMENT_OK:PLACEMENT_BLOCKED;
}
PlacementStatus place_headquarters(MatchRuntime &m,ecs::EcsEntity owner,float x,float z,ecs::EcsEntity *out,bool visible){
    if(!out)return PLACEMENT_INVALID;
    uint32_t player{};if(!match_player_index(m,owner,&player))return PLACEMENT_INVALID;
    const auto checked=placement(m,owner,m.players[player].start->building,x,z,true,visible);
    if(checked!=PLACEMENT_OK)return checked;
    const auto &def=*m.economy.buildings[m.players[player].start->building];
    struct Context {Logistics *logistics;ecs::EcsEntity owner;bool has_stock,registered;} context{m.logistics,owner,def.capacity!=nullptr,false};
    const WorldPlacementSetup setup{&context,[](void *opaque,ecs::EcsEntity e){
        auto &c=*static_cast<Context *>(opaque);const auto result=logistics_register_building(c.logistics,e);
        if(result==INVENTORY_OK){c.registered=c.has_stock;return PLACEMENT_OK;}
        return result==INVENTORY_LIMIT||result==INVENTORY_CAPACITY?PLACEMENT_LIMIT:PLACEMENT_INVALID;
    },[](void *opaque,ecs::EcsEntity e){
        auto &c=*static_cast<Context *>(opaque);return !c.registered||inventory_detach(logistics_inventory(c.logistics),e,c.owner)==INVENTORY_OK;
    }};
    ecs::EcsEntity entity{};
    const auto placed=world_place_headquarters_with(&m.world,owner,x,z,setup,&entity);
    if(placed!=PLACEMENT_OK){if(placed==PLACEMENT_INTERNAL)m.failed=true;return placed;}
    *out=entity;
    if(m.fog&&!fog_update(m.fog,m.world,sight(m)))m.failed=true;
    return PLACEMENT_OK;
}
bool observation_init(MatchRuntime &m,MatchObservation observation,uint32_t max_actors){
    if(!observation.max_bytes||size_t(max_actors)>observation.max_bytes/sizeof(MatchActorFrame))return false;
    const size_t frame_bytes=size_t(max_actors)*sizeof(MatchActorFrame);
    if(size_t(m.world.max_entities)>(observation.max_bytes-frame_bytes)/sizeof(uint32_t))return false;
    auto *frames=static_cast<MatchActorFrame *>(calloc(max_actors,sizeof(MatchActorFrame)));
    auto *indices=static_cast<uint32_t *>(calloc(m.world.max_entities,sizeof(uint32_t)));
    if(!frames||!indices){free(frames);free(indices);return false;}
    m.frames=frames;m.frame_index=indices;m.frame_capacity=max_actors;return true;
}
void clear_frames(MatchRuntime &m){for(uint32_t i=0;i<m.frame_count;++i)m.frame_index[m.frames[i].actor.index]=0;m.frame_count=0;}
MatchActorFrame *frame(MatchRuntime &m,ecs::EcsEntity actor){
    if(!actor.generation||actor.index>=m.world.max_entities)return nullptr;
    const uint32_t old=m.frame_index[actor.index];
    if(old)return m.frames[old-1].actor==actor?m.frames+old-1:nullptr;
    if(m.frame_count>=m.frame_capacity)return nullptr;
    auto &next=m.frames[m.frame_count];next={};next.actor=actor;m.frame_index[actor.index]=++m.frame_count;return &next;
}
bool capture_frames(MatchRuntime &m){
    if(!m.frames)return true;
    clear_frames(m);const uint64_t tick=logistics_tick_id(m.logistics);
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus status{};
    if(ecs::ecs_query_begin(m.world.ecs,{&m.world.motion,1},{&m.world.corpse,1},&q)!=ecs::ECS_OK)return false;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        for(uint32_t i=0;i<b.count;++i){
            const auto actor=b.entities[i];LogisticsTask logistics{};CombatTask combat{};
            const bool log=logistics_task(m.logistics,actor,&logistics)&&((logistics.phase!=LOGISTICS_COMPLETE&&logistics.phase!=LOGISTICS_PAUSED)||(logistics.commit.tick==tick&&logistics.commit.amount));
            const bool strike=combat_task(m.combat,actor,&combat)&&(combat.phase==COMBAT_STRIKING||combat.committed_hits);
            if(!log&&!strike)continue;
            auto *out=frame(m,actor);if(!out)return false;
            if(log){out->logistics_active=true;out->deposit=logistics.deposit;out->storage=logistics.storage;
                out->deposit_index=logistics.deposit_index;out->resource=logistics.resource;
                out->logistics_phase=logistics.phase;out->logistics_elapsed=logistics.elapsed_ns;out->commit=logistics.commit;}
            if(strike){
                out->combat_striking=true;out->combat_target=combat.target;
                out->combat_hits=combat.committed_hits;out->combat_elapsed=combat.elapsed_ns;
                // Terminal task finalization resets the progress clock; the
                // actual committed impact remains observable for this tick.
                if(combat.committed_hits){
                    const auto *weapon=world_attack(m.world,actor);
                    if(!weapon)return false;
                    out->combat_elapsed=weapon->impact_ns;
                }
            }
        }
    }
    if(status!=ecs::ECS_END)return false;
    // Query physical sites once, not all workers per site.
    if(ecs::ecs_query_begin(m.world.ecs,{&m.world.footprint,1},{},&q)!=ecs::ECS_OK)return false;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        for(uint32_t i=0;i<b.count;++i){ConstructionTask task{};const auto site=b.entities[i];
            if(!construction_task(m.construction,site,&task)||task.phase!=CONSTRUCTION_WORKING)continue;
            auto *out=frame(m,task.worker);if(!out)return false;out->construction_site=site;}
    }
    return status==ecs::ECS_END;
}
} // namespace
static MatchRuntime *create_match(const Content *content,const EconomyContent *economy,const EnvironmentConfig *environment,
                                  const MatchConfig &config,MatchObservation observation,char *error,size_t capacity,bool restoring){
    if(!content||!economy||!environment||(restoring&&!config.world.identity_bytes)||!config.step_ns||!config.players||!config.player_count||!config.actors.max_actors||
       config.spawn_count>config.actors.max_actors||(config.spawn_count&&!config.spawns)||!config.world.ecs.max_entities||
       config.player_count>config.world.ecs.max_entities||!isfinite(config.corpse_loot_range)||config.corpse_loot_range<0||actor_body_limit(config.actors)<config.actors.max_actors||
       actor_body_limit(config.actors)>config.world.ecs.max_entities){say(error,capacity,"Invalid match configuration");return nullptr;}
    auto *m=static_cast<MatchRuntime *>(calloc(1,sizeof(MatchRuntime)));
    if(!m){say(error,capacity,"Match allocation failed");return nullptr;}
    auto fail=[&](const char *why)->MatchRuntime *{say(error,capacity,why);match_destroy(m);return nullptr;};
    if(!economy_resolve(*economy,*content,&m->economy,config.economy_bytes,error,capacity)){match_destroy(m);return nullptr;}
    if(!world_create(&m->world,content,config.world))return fail("World creation failed");
    if(!stain_content_valid(config.stains))return fail("Invalid stain content");
    if(config.stains.fluid_count){m->stains=stain_runtime_create(config.stains,m->world,config.actors.max_actors);if(!m->stains)return fail("Stain budget exceeded");}
    if(!anatomy_configure(m->world,config.anatomy,m->economy,&config.stains))return fail("Invalid or over-budget anatomy definitions");
    if(!mobility_configure(m->world,config.locomotion))return fail("Invalid or over-budget locomotion profiles");
    if(!environment_create(&m->environment,m->world.ecs,environment,content->generation_version,content->generation_seed))return fail("Environment creation failed");
    if(config.step_ns>m->environment.minimum_duration_ns)return fail("Match tick exceeds shortest weather interval");
    m->restoring=restoring;m->step_ns=config.step_ns;m->corpse_loot_range=config.corpse_loot_range;m->player_count=config.player_count;m->initial_count=restoring?0:config.spawn_count;
    m->players=static_cast<MatchPlayer *>(calloc(config.player_count,sizeof(MatchPlayer)));
    m->owner_index=static_cast<uint32_t *>(calloc(m->world.max_entities,sizeof(uint32_t)));
    m->initial_entities=m->initial_count?static_cast<ecs::EcsEntity *>(calloc(m->initial_count,sizeof(ecs::EcsEntity))):nullptr;
    if(!m->players||!m->owner_index||(m->initial_count&&!m->initial_entities))return fail("Deployment allocation failed");
    for(uint32_t i=0;i<config.player_count;++i){
        const auto &def=config.players[i];auto &player=m->players[i];uint32_t start{};
        if(!def.id||!*def.id||strlen(def.id)>=sizeof(player.id)||!def.start||!content_find_start(*content,def.start,&start))return fail("Invalid player definition/start");
        for(uint32_t j=0;j<i;++j)if(!strcmp(m->players[j].id,def.id))return fail("Duplicate player ID");
        strcpy(player.id,def.id);player.start=content->starts+start;
        if(world_add_player(&m->world,player.start->building,&player.entity)!=ecs::ECS_OK||player.entity.index>=m->world.max_entities)return fail("Player creation failed");
        m->owner_index[player.entity.index]=i+1;
    }
    auto actor_config=config.actors;actor_config.appearances=config.appearances;actor_config.appearance_count=config.appearance_count;
    m->actors=actors_create(&m->world,actor_config);if(!m->actors)return fail("Actor runtime creation failed");
    m->death_capacity=config.actors.max_actors;
    m->dead_bodies=static_cast<ecs::EcsEntity *>(calloc(m->death_capacity,sizeof(ecs::EcsEntity)));
    if(!m->dead_bodies)return fail("Death staging allocation failed");
    m->logistics=logistics_create(&m->world,m->actors,&m->economy,config.inventory);if(!m->logistics)return fail("Logistics runtime creation failed");
    if(!anatomy_bind_inventory(m->world,logistics_inventory(m->logistics)))return fail("Anatomy equipment binding failed");
    if(!mobility_bind_inventory(m->world,logistics_inventory(m->logistics)))return fail("Locomotion inventory binding failed");
    m->construction=construction_create(&m->world,m->actors,m->logistics,&m->economy,config.construction_limit);
    m->recruitment=recruitment_create(&m->world,m->actors,m->logistics,&m->economy);
    m->combat=combat_create(&m->world,m->actors,m->economy.blocked_retry_ns,&config.damage,config.step_ns,m->stains);
    if(!m->construction||!m->recruitment||!m->combat)return fail("Work/combat runtime creation failed");
    if(!combat_bind_armor(m->combat,m->economy,logistics_inventory(m->logistics),config.armor))return fail("Invalid or over-budget armor fitting");
    m->orders=orders_create(&m->world,m->actors,m->logistics,m->construction,m->combat,config.actors.max_actors,config.pending_orders,config.order_bytes,m->economy.blocked_retry_ns);
    if(!m->orders)return fail("Order runtime creation failed");
    if(config.jobs.worker_count&&!jobs::job_config_valid(config.jobs))return fail("Invalid job policy");
    // Match currently dispatches actor work only. This upper bound cannot
    // satisfy the exact shared auto policy in a small match; avoid idle threads.
    if(jobs::job_config_would_parallel(config.jobs,config.actors.max_actors,config.actors.estimated_move_cost,jobs::job_auto)&&
       jobs::job_pool_open(&m->jobs,config.jobs).status!=jobs::job_ok)return fail("Job pool creation failed");
    if(restoring){
        // No gameplay initialization on restore candidates. Actual serialized
        // dynamic composition and inventories are rebuilt by the save loader.
        if(observation.max_bytes&&!observation_init(*m,observation,config.actors.max_actors))++m->dropped_frames;
        say(error,capacity,"");return m;
    }
    for(uint32_t i=0;i<config.player_count;++i)if(config.players[i].place_at_start){
        const auto &player=m->players[i];ecs::EcsEntity headquarters{};
        if(place_headquarters(*m,player.entity,player.start->x,player.start->z,&headquarters,false)!=PLACEMENT_OK)return fail("Authored headquarters placement failed");
    }
    if(config.spawn_count){
        auto *spawns=static_cast<ActorSpawn *>(calloc(config.spawn_count,sizeof(ActorSpawn)));if(!spawns)return fail("Spawn staging allocation failed");
        bool valid=true;
        for(uint32_t i=0;i<config.spawn_count&&valid;++i){const auto &s=config.spawns[i];uint32_t actor{};
            valid=s.player<config.player_count&&content_find_actor(*content,s.prefab,&actor);
            if(valid){
                uint64_t code=s.appearance_code;
                const auto *appearance=prefab_appearance(*content->actors[actor]);
                const auto *layout=appearance?match_appearance_layout(config,appearance->race):nullptr;
                if(s.appearance_count)valid=code==UINT64_MAX&&match_appearance_code(layout,s.appearance,s.appearance_count,&code);
                if(valid&&config.appearance_count&&code!=UINT64_MAX)valid=layout?code<layout->combinations:code==0;
                spawns[i]={m->players[s.player].entity,actor,s.x,s.z,s.body_scale,s.appearance_seed,code};
            }}
        const auto result=valid?actors_spawn(m->actors,spawns,config.spawn_count,m->initial_entities):ACTORS_INVALID;
        free(spawns);if(result!=ACTORS_OK)return fail("Authored actor deployment failed");
        for(uint32_t i=0;i<config.spawn_count;++i)if(logistics_register_actor(m->logistics,m->initial_entities[i])!=INVENTORY_OK)return fail("Initial item registration failed");
    }
    logistics_finish_bootstrap(m->logistics);
    if(!mobility_flush(m->world))return fail("Initial locomotion state invalid");
    auto *owners=static_cast<ecs::EcsEntity *>(calloc(config.player_count,sizeof(ecs::EcsEntity)));if(!owners)return fail("Fog owner staging allocation failed");
    for(uint32_t i=0;i<config.player_count;++i)owners[i]=m->players[i].entity;
    m->fog=fog_create(m->world,owners,config.player_count,config.fog_bytes,&m->jobs);free(owners);
    if(!m->fog||!fog_update(m->fog,m->world,sight(*m)))return fail("Initial visibility failed");
    // Optional observation failure never prevents an otherwise valid match.
    if(observation.max_bytes&&!observation_init(*m,observation,config.actors.max_actors))++m->dropped_frames;
    say(error,capacity,"");return m;
}
MatchRuntime *match_create(const Content *content,const EconomyContent *economy,const EnvironmentConfig *environment,
                           const MatchConfig &config,MatchObservation observation,char *error,size_t capacity){
    return create_match(content,economy,environment,config,observation,error,capacity,false);
}
MatchRuntime *match_create_checkpoint_candidate(const Content *content,const EconomyContent *economy,const EnvironmentConfig *environment,
                                                const MatchConfig &config,MatchObservation observation,char *error,size_t capacity){
    return create_match(content,economy,environment,config,observation,error,capacity,true);
}
void match_destroy(MatchRuntime *m){
    if(!m)return;
    if(m->jobs.state)jobs::job_pool_close(&m->jobs);
    orders_destroy(m->orders);combat_destroy(m->combat);stain_runtime_destroy(m->stains);recruitment_destroy(m->recruitment);construction_destroy(m->construction);
    logistics_destroy(m->logistics);actors_destroy(m->actors);fog_destroy(m->fog);world_destroy(&m->world);economy_definitions_destroy(&m->economy);
    free(m->dead_bodies);free(m->players);free(m->owner_index);free(m->initial_entities);free(m->frames);free(m->frame_index);free(m);
}
bool match_tick(MatchRuntime *m){
    if(!m||m->failed||m->restoring||m->tick==UINT64_MAX)return false;
    const auto dt=m->step_ns;bool killed=false;
    if(!environment_tick(m->environment,dt)||!actors_tick(m->actors,float(double(dt)*1e-9),m->jobs.state?&m->jobs:nullptr)||
       !logistics_tick(m->logistics,dt)||!construction_tick(m->construction,dt)||!recruitment_tick(m->recruitment,dt)||
       !fog_update(m->fog,m->world,sight(*m))||!combat_tick(m->combat,dt,match_target_visible,m,&killed,m->tick+1)||
       (killed&&!fog_update(m->fog,m->world,sight(*m)))){
        m->failed=true;return false;
    }
    if(!capture_frames(*m)){clear_frames(*m);++m->dropped_frames;}
    if(killed){
        const uint32_t count=combat_death_count(m->combat);
        if(!count||count>m->death_capacity){m->failed=true;return false;}
        for(uint32_t i=0;i<count;++i){
            const auto body=combat_death(m->combat,i);m->dead_bodies[i]=body;
            if(!orders_retire_dead_actor(m->orders,body)||!logistics_retire_dead_actor(m->logistics,body)||
               !construction_retire_dead_worker(m->construction,body)||!combat_retire_dead_actor(m->combat,body)){
                m->failed=true;return false;
            }
        }
        if(!actors_retire_bodies(m->actors,m->dead_bodies,count,m->tick+1)){m->failed=true;return false;}
    }
    if(!orders_tick(m->orders,dt,match_target_visible,m)){m->failed=true;return false;}
    const auto *weather=environment_sample(m->environment);
    if(m->stains&&(!weather||!stain_runtime_commit(m->stains,dt,weather->rain))){m->failed=true;return false;}
    if(!mobility_flush(m->world)){m->failed=true;return false;}
    ++m->tick;return true;
}
const AppearanceLayout *match_appearance_layout(const MatchConfig &config,const char *race){
    return appearance_layout_find(config.appearances,config.appearance_count,race);
}
bool match_appearance_code(const AppearanceLayout *layout,const MatchAppearanceChoice *selected,uint32_t count,uint64_t *out){
    if(!layout||!selected||!out||count!=layout->count||!count)return false;
    uint64_t code=0,multiplier=1;
    for(uint32_t i=0;i<count;++i){
        const auto &group=layout->groups[i];uint32_t choice=0;
        if(strcmp(group.id,selected[i].group)||!group.count||multiplier>UINT64_MAX/group.count)return false;
        while(choice<group.count&&strcmp(group.choices[choice].id,selected[i].choice))++choice;
        if(choice==group.count)return false;
        code+=multiplier*choice;multiplier*=group.count;
    }
    if(multiplier!=layout->combinations)return false;
    *out=code;return true;
}
bool match_player_index(const MatchRuntime &m,ecs::EcsEntity owner,uint32_t *out){
    if(!out||!owner.generation||owner.index>=m.world.max_entities||!m.owner_index)return false;
    const auto encoded=m.owner_index[owner.index];
    if(!encoded||encoded>m.player_count||m.players[encoded-1].entity!=owner||!ecs::ecs_alive(m.world.ecs,owner))return false;
    *out=encoded-1;return true;
}
bool match_visible(const MatchRuntime &m,ecs::EcsEntity owner,float x,float z){uint32_t player{};return m.fog&&match_player_index(m,owner,&player)&&fog_point(m.fog,m.world,player,x,z)==FOG_VISIBLE;}
bool match_target_visible(void *context,ecs::EcsEntity owner,ecs::EcsEntity target){
    if(!context)return false;
    const auto &m=*static_cast<const MatchRuntime *>(context);const auto *p=get<scene::Transform>(m,target,m.world.scene.local);
    return p&&match_visible(m,owner,p->translation.x,p->translation.z);
}
namespace {bool accepts_command(const MatchRuntime *,ecs::EcsEntity);}
OrderResult match_issue(MatchRuntime *m,ecs::EcsEntity owner,const ecs::EcsEntity *members,uint32_t count,OrderCommand command,bool append){
    if(!m||m->failed||m->restoring)return {ORDER_INVALID,0,count,0};
    if(!accepts_command(m,owner))return {ORDER_OWNER,0,count,0};
    return orders_issue(m->orders,owner,members,count,command,append,match_target_visible,m);
}
OrderResult match_issue_key(MatchRuntime *m,ecs::EcsEntity owner,const ecs::EcsEntity *members,uint32_t count,const char *key,OrderCommand command,bool append){
    if(!order_kind(key,&command.kind))return {ORDER_INVALID,0,count,0};
    return match_issue(m,owner,members,count,command,append);
}
namespace {
bool accepts_command(const MatchRuntime *m,ecs::EcsEntity owner){
    uint32_t player{};return m&&!m->failed&&!m->restoring&&match_player_index(*m,owner,&player);
}
bool owned_live_mover(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor){
    return world_motion(m.world,actor)&&world_alive(m.world,actor)&&world_owner(m.world,actor)==owner;
}
}
namespace {
bool idle_order_actor(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor){
    if(!accepts_command(&m,owner)||!owned_live_mover(m,owner,actor))return false;
    OrderView queue{};const auto *move=get<MoveOrder>(m,actor,m.world.movement);
    return move&&!move->route.generation&&(move->state==MOVE_IDLE||move->state==MOVE_ARRIVED)&&
           !(orders_view(m.orders,actor,&queue)&&(queue.active||queue.pending));
}
}
bool match_order_can_issue(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,const OrderCommand &command){
    return accepts_command(m,owner)&&orders_can_issue(m->orders,owner,actor,command,match_target_visible,m);
}
bool match_can_change_equipment(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor){
    LogisticsTask task{};
    return idle_order_actor(m,owner,actor)&&
           (!logistics_task(m.logistics,actor,&task)||task.phase==LOGISTICS_COMPLETE);
}
namespace {
ImmediateResult result(uint32_t status,uint32_t success){return {status==success,status,{}};}
ImmediateResult execute_recipe(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){return result(logistics_recipe_start(m.logistics,owner,c.subject,c.choice),LOGISTICS_OK);}
ImmediateResult execute_recruit(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){return result(recruitment_start(m.recruitment,owner,c.subject,c.choice),RECRUITMENT_OK);}
ImmediateResult execute_cancel_recruit(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){return result(recruitment_cancel(m.recruitment,owner,c.subject),RECRUITMENT_OK);}
ImmediateResult execute_equip(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    return result(match_can_change_equipment(m,owner,c.subject)?logistics_equip_slot_from_storage(m.logistics,owner,c.subject,c.storage,c.slot,c.choice):INVENTORY_INVALID,INVENTORY_OK);
}
ImmediateResult execute_equip_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    return result(match_can_change_equipment(m,owner,c.subject)?logistics_equip_item_instance(m.logistics,owner,c.subject,c.storage,c.slot):INVENTORY_INVALID,INVENTORY_OK);
}
ImmediateResult execute_unequip(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    return result(match_can_change_equipment(m,owner,c.subject)?inventory_unequip_slot(logistics_inventory(m.logistics),owner,c.subject,c.slot):INVENTORY_INVALID,INVENTORY_OK);
}
bool loot_access(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity body){
    if(!world_corpse(m.world,body)||!match_can_change_equipment(m,owner,actor)||!(m.corpse_loot_range>0))return false;
    const auto *from=get<scene::Transform>(m,body,m.world.scene.local);
    const auto *to=get<scene::Transform>(m,actor,m.world.scene.local);
    if(!from||!to||!match_visible(m,owner,from->translation.x,from->translation.z))return false;
    const double dx=double(from->translation.x)-to->translation.x,dy=double(from->translation.y)-to->translation.y,
                 dz=double(from->translation.z)-to->translation.z;
    const double distance2=dx*dx+dy*dy+dz*dz;
    return isfinite(distance2)&&distance2<=double(m.corpse_loot_range)*m.corpse_loot_range;
}
ImmediateResult execute_loot(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    if(!loot_access(m,owner,c.subject,c.storage))return {false,INVENTORY_INVALID,{}};
    return result(inventory_loot_corpse(logistics_inventory(m.logistics),m.world,owner,c.storage,c.subject,{c.choice,c.quantity},c.slot),INVENTORY_OK);
}
ImmediateResult execute_loot_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    auto *stock=logistics_inventory(m.logistics);ItemInstanceView view{};
    if(!inventory_instance_view(stock,c.storage,&view))return {false,INVENTORY_STALE,{}};
    if(!loot_access(m,owner,c.subject,view.container))return {false,INVENTORY_INVALID,{}};
    return result(inventory_loot_instance(stock,m.world,owner,c.storage,c.subject),INVENTORY_OK);
}
ImmediateResult execute_dispose(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto body=c.subject;
    if(world_owner(m.world,body)!=owner)return {false,INVENTORY_OWNER,{}};
    if(!world_corpse(m.world,body))return {false,INVENTORY_INVALID,{}};
    auto *stock=logistics_inventory(m.logistics);InventoryTotals total{};
    if(inventory_totals(stock,body,&total)){
        if(total.units||total.equipped_slots)return {false,INVENTORY_NOT_EMPTY,{}};
        const auto detached=inventory_detach(stock,body,owner);if(detached!=INVENTORY_OK)return {false,detached,{}};
    }else if(inventory_has_container(stock,body)||world_inventory_capacity(m.world,body))return {false,INVENTORY_INVALID,{}};
    if(ecs::ecs_despawn(m.world.ecs,body)!=ecs::ECS_OK||!actors_refresh_population(m.actors)){m.failed=true;return {false,INVENTORY_INVALID,{}};}
    return {true,INVENTORY_OK,{}};
}
ImmediateResult execute_retry(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,LOGISTICS_OWNER,{}};
    // Retry continues paused work; it cannot override an unrelated route/FIFO.
    return result(idle_order_actor(m,owner,c.subject)?logistics_retry(m.logistics,owner,c.subject):LOGISTICS_INTERRUPTED,LOGISTICS_OK);
}
ImmediateResult execute_found(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    ecs::EcsEntity entity{};const auto status=place_headquarters(m,owner,c.x,c.z,&entity,true);
    return {status==PLACEMENT_OK,status,status==PLACEMENT_OK?entity:ecs::EcsEntity{}};
}
ImmediateResult execute_place(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto checked=placement(m,owner,c.choice,c.x,c.z,false,true);
    if(checked!=PLACEMENT_OK)return {false,checked==PLACEMENT_LIMIT?CONSTRUCTION_LIMIT:checked==PLACEMENT_INVALID?CONSTRUCTION_INVALID:CONSTRUCTION_PLACEMENT,{}};
    ecs::EcsEntity entity{};const auto status=construction_place(m.construction,owner,c.choice,c.x,c.z,&entity);
    return {status==CONSTRUCTION_OK,status,entity,true};
}
struct ImmediateHandler {ImmediateKind kind;const char *key;uint32_t denied;ImmediateResult (*execute)(MatchRuntime &,ecs::EcsEntity,const ImmediateCommand &);};
constexpr ImmediateHandler immediates[]{
    {IMMEDIATE_RECIPE,"match.recipe_start",LOGISTICS_OWNER,execute_recipe},
    {IMMEDIATE_RECRUIT,"match.recruitment_start",RECRUITMENT_OWNER,execute_recruit},
    {IMMEDIATE_CANCEL_RECRUIT,"match.recruitment_cancel",RECRUITMENT_OWNER,execute_cancel_recruit},
    {IMMEDIATE_EQUIP_SLOT,"match.equip_slot",INVENTORY_OWNER,execute_equip},
    {IMMEDIATE_UNEQUIP_SLOT,"match.unequip_slot",INVENTORY_OWNER,execute_unequip},
    {IMMEDIATE_DISPOSE_CORPSE,"match.dispose_empty_corpse",INVENTORY_OWNER,execute_dispose},
    {IMMEDIATE_RETRY_LOGISTICS,"match.retry_logistics",LOGISTICS_OWNER,execute_retry},
    {IMMEDIATE_FOUND,"match.place_headquarters",PLACEMENT_INVALID,execute_found},
    {IMMEDIATE_PLACE_SITE,"match.place_site",CONSTRUCTION_INVALID,execute_place},
    {IMMEDIATE_LOOT_CORPSE,"match.loot_corpse",INVENTORY_OWNER,execute_loot},
    {IMMEDIATE_LOOT_INSTANCE,"match.loot_item_instance",INVENTORY_OWNER,execute_loot_instance},
    {IMMEDIATE_EQUIP_INSTANCE,"match.equip_item_instance",INVENTORY_OWNER,execute_equip_instance}};
constexpr bool immediate_handlers_valid(){
    if(sizeof(immediates)/sizeof(*immediates)!=IMMEDIATE_EQUIP_INSTANCE+1)return false;
    for(uint32_t i=0;i<sizeof(immediates)/sizeof(*immediates);++i){const auto &h=immediates[i];if(h.kind!=ImmediateKind(i)||!h.key||!*h.key||!h.execute)return false;
        for(uint32_t j=0;j<i;++j){const char *a=h.key,*b=immediates[j].key;while(*a&&*a==*b){++a;++b;}if(*a==*b)return false;}}
    return true;
}
static_assert(immediate_handlers_valid());
const ImmediateHandler *immediate_handler(ImmediateKind kind){return uint32_t(kind)<sizeof(immediates)/sizeof(*immediates)?immediates+uint32_t(kind):nullptr;}
}
const char *immediate_key(ImmediateKind kind){const auto *h=immediate_handler(kind);return h?h->key:nullptr;}
ImmediateResult match_execute_immediate(MatchRuntime *m,ecs::EcsEntity owner,ImmediateKind kind,const ImmediateCommand &c){
    const auto *h=immediate_handler(kind);if(!h)return {};
    if(!accepts_command(m,owner))return {false,h->denied,{}};
    const auto result=h->execute(*m,owner,c);
    // Native writes are committed before this derived publication boundary.
    // An invariant failure stops authority; no ordinary command can fail here.
    if(!mobility_flush(m->world))m->failed=true;
    return result;
}
ImmediateResult match_execute_immediate_key(MatchRuntime *m,ecs::EcsEntity owner,const char *key,const ImmediateCommand &c){
    if(key)for(const auto &h:immediates)if(!strcmp(h.key,key))return match_execute_immediate(m,owner,h.kind,c);
    return {};
}
// Typed compatibility adapters delegate to the same authoritative boundary.
LogisticsStatus match_recipe_start(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recipe){return LogisticsStatus(match_execute_immediate(m,owner,IMMEDIATE_RECIPE,{building,{},recipe}).native_status);}
RecruitmentStatus match_recruitment_start(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recruitment){return RecruitmentStatus(match_execute_immediate(m,owner,IMMEDIATE_RECRUIT,{building,{},recruitment}).native_status);}
RecruitmentStatus match_recruitment_cancel(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity building){return RecruitmentStatus(match_execute_immediate(m,owner,IMMEDIATE_CANCEL_RECRUIT,{building}).native_status);}
InventoryStatus match_equip_slot(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity storage,uint32_t slot,uint32_t resource){return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_EQUIP_SLOT,{actor,storage,resource,slot}).native_status);}
InventoryStatus match_equip_item_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t item_identity,uint32_t slot){
    if(!m)return INVENTORY_INVALID;
    const auto item=world_resolve_identity(m->world,item_identity);
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_EQUIP_INSTANCE,{actor,item,0,slot}).native_status);
}
InventoryStatus match_unequip_slot(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot){return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_UNEQUIP_SLOT,{actor,{},0,slot}).native_status);}
InventoryStatus match_loot_item_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity item){
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_LOOT_INSTANCE,{actor,item}).native_status);
}
InventoryStatus match_loot_corpse(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity body,ResourceAmount amount,uint32_t source_slot){
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_LOOT_CORPSE,{actor,body,amount.resource,source_slot,0,0,amount.quantity}).native_status);
}
InventoryStatus match_dispose_empty_corpse(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity body){return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_DISPOSE_CORPSE,{body}).native_status);}
LogisticsStatus match_retry_logistics(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor){return LogisticsStatus(match_execute_immediate(m,owner,IMMEDIATE_RETRY_LOGISTICS,{actor}).native_status);}
PlacementStatus match_check_placement(const MatchRuntime &m,ecs::EcsEntity owner,uint32_t definition,float x,float z,bool hq){return placement(m,owner,definition,x,z,hq,true);}
PlacementChoice match_snap_placement(MatchRuntime &m,ecs::EcsEntity owner,uint32_t definition,float x,float z,bool hq,float radius){
    struct Context {MatchRuntime *match;ecs::EcsEntity owner;uint32_t definition;float x,z,radius;bool hq;PlacementChoice result;};
    Context context{&m,owner,definition,x,z,radius,hq,{x,z,PLACEMENT_INVALID}};
    auto run=[](void *opaque){auto &c=*static_cast<Context *>(opaque);
        c.result=placement_snap(c.match->world.map,c.x,c.z,c.radius,[](void *ctx,float px,float pz){
            const auto &v=*static_cast<Context *>(ctx);return placement(*v.match,v.owner,v.definition,px,pz,v.hq,true);
        },&c);
    };
    if(m.world.placement_batch_active)run(&context);
    else if(!world_placement_batch(&m.world,run,&context))return {x,z,PLACEMENT_INVALID};
    return context.result;
}
PlacementStatus match_place_headquarters(MatchRuntime *m,ecs::EcsEntity owner,float x,float z,ecs::EcsEntity *out){
    if(!out)return PLACEMENT_INVALID;
    const auto result=match_execute_immediate(m,owner,IMMEDIATE_FOUND,{{},{},0,0,x,z});if(result.accepted)*out=result.created;
    return PlacementStatus(result.native_status);
}
ConstructionStatus match_place_site(MatchRuntime *m,ecs::EcsEntity owner,uint32_t definition,float x,float z,ecs::EcsEntity *out){
    if(!out)return CONSTRUCTION_INVALID;
    const auto result=match_execute_immediate(m,owner,IMMEDIATE_PLACE_SITE,{{},{},definition,0,x,z});if(result.wrote_created)*out=result.created;
    return ConstructionStatus(result.native_status);
}
const MatchActorFrame *match_actor_frame(const MatchRuntime &m,ecs::EcsEntity actor){
    if(!m.frame_index||!actor.generation||actor.index>=m.world.max_entities)return nullptr;
    const auto index=m.frame_index[actor.index];return index&&index<=m.frame_count&&m.frames[index-1].actor==actor?m.frames+index-1:nullptr;
}
bool match_observed_logistics(const MatchRuntime *m,const Logistics *system,ecs::EcsEntity e,LogisticsTask *out){
    if(!m)return logistics_task(system,e,out);
    const auto *f=match_actor_frame(*m,e);
    if(!out||!f||!f->logistics_active)return false;
    *out={};out->deposit=f->deposit;out->storage=f->storage;out->elapsed_ns=f->logistics_elapsed;
    out->commit=f->commit;out->deposit_index=f->deposit_index;out->resource=f->resource;out->phase=f->logistics_phase;
    return true;
}
bool match_observed_combat(const MatchRuntime *m,const Combat *system,ecs::EcsEntity e,CombatTask *out){
    if(!m)return combat_task(system,e,out);
    const auto *f=match_actor_frame(*m,e);
    if(!out||!f||!f->combat_striking)return false;
    *out={};out->target=f->combat_target;out->elapsed_ns=f->combat_elapsed;out->committed_hits=f->combat_hits;out->phase=COMBAT_STRIKING;
    return true;
}
} // namespace veingine::examples::veinbash
