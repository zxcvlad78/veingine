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
       config.player_count>config.world.ecs.max_entities||!isfinite(config.corpse_loot_range)||config.corpse_loot_range<0||!isfinite(config.ground_item_reach)||config.ground_item_reach<0||
       (config.ground_item_reach>0&&!content->physical_inventory_profile)||actor_body_limit(config.actors)<config.actors.max_actors||
       actor_body_limit(config.actors)>config.world.ecs.max_entities||
       bool(config.initial_instance_count)!=bool(config.initial_instances)||
       (config.initial_instance_count&&!content->physical_inventory_profile)||
       (content->physical_inventory_profile&&!config.inventory.max_instances)){say(error,capacity,"Invalid match configuration");return nullptr;}
    // An explicitly authored physical inventory + anatomy profile is
    // admitted locally through the cold structural/custody validation below.
    // Armor fitting uses the same cold exact-item anchor validation. Network
    // replication remains independently gated.
    auto *m=static_cast<MatchRuntime *>(calloc(1,sizeof(MatchRuntime)));
    if(!m){say(error,capacity,"Match allocation failed");return nullptr;}
    auto fail=[&](const char *why)->MatchRuntime *{say(error,capacity,why);match_destroy(m);return nullptr;};
    if(!economy_resolve(*economy,*content,&m->economy,config.economy_bytes,error,capacity)){match_destroy(m);return nullptr;}
    for(uint32_t i=0;i<m->economy.recipe_count;++i){
        uint32_t unique{};
        if(!economy_recipe_unique_outputs(*content,m->economy.recipes[i],&unique)||
           unique>config.inventory.max_instances||unique>config.world.ecs.max_entities)
            return fail("Physical recipe output exceeds unique instance capacity");
    }
    if(!world_create(&m->world,content,config.world))return fail("World creation failed");
    if(!stain_content_valid(config.stains))return fail("Invalid stain content");
    if(config.stains.fluid_count){m->stains=stain_runtime_create(config.stains,m->world,config.actors.max_actors);if(!m->stains)return fail("Stain budget exceeded");}
    if(!anatomy_configure(m->world,config.anatomy,m->economy,&config.stains))return fail("Invalid or over-budget anatomy definitions");
    if(!mobility_configure(m->world,config.locomotion))return fail("Invalid or over-budget locomotion profiles");
    if(!environment_create(&m->environment,m->world.ecs,environment,content->generation_version,content->generation_seed))return fail("Environment creation failed");
    if(config.step_ns>m->environment.minimum_duration_ns)return fail("Match tick exceeds shortest weather interval");
    m->restoring=restoring;m->step_ns=config.step_ns;m->corpse_loot_range=config.corpse_loot_range;m->ground_item_reach=config.ground_item_reach;m->player_count=config.player_count;m->initial_count=restoring?0:config.spawn_count;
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
    m->logistics=logistics_create(&m->world,m->actors,&m->economy,config.inventory,config.actors.max_actors,config.ground_item_reach);if(!m->logistics)return fail("Logistics runtime creation failed");
    if(!anatomy_bind_inventory(m->world,logistics_inventory(m->logistics),m->economy))return fail("Anatomy equipment binding failed");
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
    uint64_t instances=0;
    for(uint32_t i=0;i<config.initial_instance_count;++i){
        const auto &def=config.initial_instances[i];uint32_t resource{};
        if(!def.resource||!def.count||def.player>=config.player_count||
           def.count>config.inventory.max_instances-instances||!config.players[def.player].place_at_start||
           !content_find_resource(*content,def.resource,&resource)||
           !prefab_instance_item(*content->resources[resource])||(def.require_container&&!prefab_inventory_capacity(*content->resources[resource])))
            return fail("Invalid initial physical instance supply");
        instances+=def.count;
        const bool bag=prefab_inventory_capacity(*content->resources[resource])!=nullptr;
        const auto owner=m->players[def.player].entity;
        const auto *player=get<Player>(*m,owner,m->world.player);
        if(!player||!player->headquarters.generation)return fail("Initial physical supply needs actual HQ");
        for(uint32_t j=0;j<def.count;++j){
            ecs::EcsEntity item{};
            const auto status=bag?inventory_seed_container_instance(logistics_inventory(m->logistics),owner,player->headquarters,resource,&item):
                inventory_seed_instance(logistics_inventory(m->logistics),owner,player->headquarters,resource,&item);
            if(status!=INVENTORY_OK)return fail("Initial physical instance supply failed");
        }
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
void match_checkpoint_refresh_observation(MatchRuntime &m){
    if(!m.restoring)return;
    if(!capture_frames(m)){clear_frames(m);++m.dropped_frames;return;}
    for(uint32_t i=0;i<m.frame_count;++i){m.frames[i].commit={};m.frames[i].combat_hits=0;}
}
void match_destroy(MatchRuntime *m){
    if(!m)return;
    // Match teardown consumes the owning pointer. Never release simulation
    // storage if a native worker close could not be completed.
    if(m->jobs.state&&jobs::job_pool_close(&m->jobs).status!=jobs::job_ok){
        fprintf(stderr,"MatchRuntime: job pool close failed; refusing simulation destruction\n");abort();
    }
    orders_destroy(m->orders);combat_destroy(m->combat);stain_runtime_destroy(m->stains);recruitment_destroy(m->recruitment);construction_destroy(m->construction);
    logistics_destroy(m->logistics);actors_destroy(m->actors);fog_destroy(m->fog);world_destroy(&m->world);economy_definitions_destroy(&m->economy);
    free(m->dead_bodies);free(m->players);free(m->owner_index);free(m->initial_entities);free(m->frames);free(m->frame_index);free(m);
}
namespace {
struct GroundFog {MatchRuntime *match;uint64_t revision;};
bool refresh_ground_fog(GroundFog &state){
    auto &m=*state.match;const auto revision=map_revision(m.world.map);
    if(revision==state.revision)return !m.failed;
    if(!fog_update(m.fog,m.world,sight(m))){m.failed=true;return false;}
    state.revision=revision;return true;
}
bool commit_ground_contacts(MatchRuntime &m){
    GroundFog state{&m,map_revision(m.world.map)};
    const auto visible=[](void *ctx,ecs::EcsEntity owner,float x,float z){
        auto &v=*static_cast<GroundFog *>(ctx);return refresh_ground_fog(v)&&match_visible(*v.match,owner,x,z);
    };
    return logistics_commit_ground_contacts(m.logistics,visible,&state)&&refresh_ground_fog(state);
}
}
bool match_tick(MatchRuntime *m){
    if(!m||m->failed||m->restoring||m->tick==UINT64_MAX)return false;
    const auto dt=m->step_ns;bool killed=false;
    if(!environment_tick(m->environment,dt)||!actors_tick(m->actors,float(double(dt)*1e-9),m->jobs.state?&m->jobs:nullptr)||
       !logistics_tick(m->logistics,dt)||!construction_tick(m->construction,dt)||!recruitment_tick(m->recruitment,dt)||
       !fog_update(m->fog,m->world,sight(*m))||
       !commit_ground_contacts(*m)||!combat_tick(m->combat,dt,match_target_visible,m,&killed,m->tick+1)||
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
    return world_live_motion(m.world,actor)&&world_owner(m.world,actor)==owner;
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
ImmediateResult execute_cancel_recipe(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){return result(logistics_recipe_cancel(m.logistics,owner,c.subject),LOGISTICS_OK);}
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
}
bool match_corpse_observable(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity body){
    if(!accepts_command(&m,owner)||!owned_live_mover(m,owner,actor)||!world_corpse(m.world,body)||
       world_alive(m.world,body)||!(m.corpse_loot_range>0))return false;
    const auto *from=get<scene::Transform>(m,body,m.world.scene.local);
    const auto *to=get<scene::Transform>(m,actor,m.world.scene.local);
    if(!from||!to||!match_visible(m,owner,from->translation.x,from->translation.z))return false;
    const double dx=double(from->translation.x)-to->translation.x,dy=double(from->translation.y)-to->translation.y,
                 dz=double(from->translation.z)-to->translation.z;
    const double distance2=dx*dx+dy*dy+dz*dz;
    return isfinite(distance2)&&distance2<=double(m.corpse_loot_range)*m.corpse_loot_range;
}
namespace {
bool loot_access(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity body){
    return match_corpse_observable(m,owner,actor,body)&&match_can_change_equipment(m,owner,actor);
}
InventoryStatus corpse_slot_transfer(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c,bool instance,bool commit){
    if(!owned_live_mover(m,owner,c.subject))return INVENTORY_OWNER;
    if(!loot_access(m,owner,c.subject,c.storage)||c.slot==inventory_no_item||
       c.endpoint.slot==inventory_no_item||c.endpoint.container!=c.storage)return INVENTORY_INVALID;
    auto *stock=logistics_inventory(m.logistics);
    const InventoryEndpoint destination{c.subject,c.slot};
    if(instance)return inventory_loot_instance_exact(stock,m.world,owner,world_resolve_identity(m.world,c.grid_identity),
        c.endpoint,c.source_revision,destination,c.destination_revision,commit);
    return inventory_loot_grip_exact(stock,m.world,owner,c.endpoint,c.source_revision,destination,c.destination_revision,{c.choice,c.quantity},commit);
}
ImmediateResult execute_loot_slot_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    return result(corpse_slot_transfer(m,owner,c,true,true),INVENTORY_OK);
}
ImmediateResult execute_loot_grip(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    return result(corpse_slot_transfer(m,owner,c,false,true),INVENTORY_OK);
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
    // Retry the exact paused logistics command without discarding its FIFO.
    // Unrelated active commands and moving actors remain out of bounds.
    const auto *move=get<MoveOrder>(m,c.subject,m.world.movement);
    const bool own_task=move&&!move->route.generation&&(move->state==MOVE_IDLE||move->state==MOVE_ARRIVED)&&
        orders_active_logistics(m.orders,c.subject,owner);
    return result((own_task||idle_order_actor(m,owner,c.subject))?logistics_retry(m.logistics,owner,c.subject):LOGISTICS_INTERRUPTED,LOGISTICS_OK);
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
}
bool match_ground_observable(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float y,float z){
    if(!accepts_command(&m,owner)||!owned_live_mover(m,owner,actor)||
       !m.world.content->physical_inventory_profile||!(m.ground_item_reach>0)||
       !world_physical_inventory(m.world,actor)||
       !isfinite(x)||!isfinite(y)||!isfinite(z)||!match_visible(m,owner,x,z))return false;
    const auto *from=get<scene::Transform>(m,actor,m.world.scene.local);if(!from)return false;
    const double dx=double(from->translation.x)-x,dy=double(from->translation.y)-y,dz=double(from->translation.z)-z;
    const double distance2=dx*dx+dy*dy+dz*dz;
    return isfinite(distance2)&&distance2<=double(m.ground_item_reach)*m.ground_item_reach;
}
bool match_storage_observable(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity storage){
    if(!accepts_command(&m,owner)||!m.world.content->storage_grid_profile||!world_physical_inventory(m.world,actor)||
       !owned_live_mover(m,owner,actor)||!logistics_storage_equipment_access(m.logistics,owner,actor,storage))return false;
    LogisticsAccess p{};return logistics_building_access(m.logistics,owner,storage,&p)&&match_visible(m,owner,p.x,p.z);
}
namespace {
bool ground_access(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float y,float z){
    return match_ground_observable(m,owner,actor,x,y,z)&&match_can_change_equipment(m,owner,actor);
}
ImmediateResult execute_drop_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    float y{};
    if(!map_sample_walkable(m.world.map,c.x,c.z,&y)||!ground_access(m,owner,c.subject,c.x,y,c.z))return {false,INVENTORY_INVALID,{}};
    return result(inventory_drop_instance(logistics_inventory(m.logistics),owner,c.subject,c.storage,c.slot,c.source_revision,c.x,c.z),INVENTORY_OK);
}
ImmediateResult execute_pickup_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    auto *stock=logistics_inventory(m.logistics);GroundItemView ground{};
    if(!inventory_ground_view(stock,c.storage,&ground))return {false,INVENTORY_STALE,{}};
    if(!ground_access(m,owner,c.subject,ground.x,ground.y,ground.z))return {false,INVENTORY_INVALID,{}};
    return result(inventory_pickup_instance(stock,owner,c.subject,c.storage,c.slot,c.source_revision,c.destination_revision),INVENTORY_OK);
}
ImmediateResult ground_drop_stack(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c,bool commit){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    float y{};
    if(!map_sample_walkable(m.world.map,c.x,c.z,&y)||!ground_access(m,owner,c.subject,c.x,y,c.z))return {false,INVENTORY_INVALID,{}};
    ecs::EcsEntity item{};const auto rc=inventory_drop_stack(logistics_inventory(m.logistics),owner,c.subject,c.endpoint,
        {c.choice,c.quantity},c.source_revision,c.x,c.z,&item,commit);
    return {rc==INVENTORY_OK,rc,item,commit&&rc==INVENTORY_OK};
}
ImmediateResult execute_drop_stack(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){return ground_drop_stack(m,owner,c,true);}
ImmediateResult ground_pickup_stack(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c,bool commit){
    if(!owned_live_mover(m,owner,c.subject))return {false,INVENTORY_OWNER,{}};
    auto *stock=logistics_inventory(m.logistics);GroundStackView ground{};
    if(!inventory_ground_stack_view(stock,c.storage,&ground))return {false,INVENTORY_STALE,{}};
    if(!ground_access(m,owner,c.subject,ground.x,ground.y,ground.z))return {false,INVENTORY_INVALID,{}};
    return result(inventory_pickup_stack(stock,owner,c.subject,c.storage,c.endpoint,c.quantity,c.source_revision,c.destination_revision,commit),INVENTORY_OK);
}
ImmediateResult execute_pickup_stack(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){return ground_pickup_stack(m,owner,c,true);}
InventoryStatus grid_command_access(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    if(!owned_live_mover(m,owner,c.subject))return INVENTORY_OWNER;
    if(!m.world.content->storage_grid_profile||!match_can_change_equipment(m,owner,c.subject))return INVENTORY_INVALID;
    ItemInstanceView item{};
    if(!inventory_instance_view(logistics_inventory(m.logistics),c.storage,&item)||item.container!=c.subject||item.slot==inventory_no_item)return INVENTORY_STALE;
    return INVENTORY_OK;
}
InventoryStatus grid_transfer(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c,bool instance,InventoryGridMode mode){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return rc;
    auto *stock=logistics_inventory(m.logistics);
    if(instance)return inventory_grid_transfer_instance(stock,owner,c.storage,c.grid_destination,{c.subject,c.slot},
        c.grid_transfer,world_resolve_identity(m.world,c.grid_identity),c.grid_placement,mode);
    return inventory_grid_transfer(stock,owner,c.storage,c.grid_destination,{c.subject,c.slot},
        c.grid_transfer,c.grid_identity,c.quantity,c.grid_placement,c.grid_merge,mode);
}
ImmediateResult execute_grid_transfer(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    return result(grid_transfer(m,owner,c,false,InventoryGridMode::commit),INVENTORY_OK);
}
ImmediateResult execute_grid_transfer_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    return result(grid_transfer(m,owner,c,true,InventoryGridMode::commit),INVENTORY_OK);
}
ImmediateResult execute_grid_stow(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    return result(inventory_grid_stow(logistics_inventory(m.logistics),owner,{c.subject,c.slot},c.storage,
        {c.source_revision,c.destination_revision},{c.choice,c.quantity},c.grid_placement,c.grid_identity),INVENTORY_OK);
}
ImmediateResult execute_grid_take(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    return result(inventory_grid_take(logistics_inventory(m.logistics),owner,c.storage,c.grid_identity,{c.subject,c.slot},
        {c.source_revision,c.destination_revision},c.quantity),INVENTORY_OK);
}
ImmediateResult execute_grid_reposition(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    return result(inventory_grid_reposition(logistics_inventory(m.logistics),owner,c.storage,c.grid_identity,c.destination_revision,c.grid_placement),INVENTORY_OK);
}
ImmediateResult execute_grid_stow_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    return result(inventory_grid_stow_instance(logistics_inventory(m.logistics),owner,{c.subject,c.slot},c.storage,
        {c.source_revision,c.destination_revision},world_resolve_identity(m.world,c.grid_identity),c.grid_placement),INVENTORY_OK);
}
ImmediateResult execute_grid_take_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    return result(inventory_grid_take_instance(logistics_inventory(m.logistics),owner,c.storage,world_resolve_identity(m.world,c.grid_identity),
        {c.subject,c.slot},{c.source_revision,c.destination_revision}),INVENTORY_OK);
}
ImmediateResult execute_grid_reposition_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    return result(inventory_grid_reposition_instance(logistics_inventory(m.logistics),owner,c.storage,world_resolve_identity(m.world,c.grid_identity),
        c.destination_revision,c.grid_placement),INVENTORY_OK);
}
ImmediateResult execute_grid_drop_stack(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    float y{};if(!map_sample_walkable(m.world.map,c.x,c.z,&y)||!ground_access(m,owner,c.subject,c.x,y,c.z))return result(INVENTORY_INVALID,INVENTORY_OK);
    ecs::EcsEntity item{};const auto state=inventory_grid_drop_stack(logistics_inventory(m.logistics),owner,c.storage,c.grid_identity,
        {c.subject,c.slot},{c.source_revision,c.destination_revision},c.quantity,c.x,c.z,&item);
    return {state==INVENTORY_OK,state,item,state==INVENTORY_OK};
}
ImmediateResult execute_grid_pickup_stack(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    auto *stock=logistics_inventory(m.logistics);const auto entity=world_resolve_identity(m.world,c.ground_identity);GroundStackView ground{};
    if(!inventory_ground_stack_view(stock,entity,&ground))return result(INVENTORY_STALE,INVENTORY_OK);
    if(!ground_access(m,owner,c.subject,ground.x,ground.y,ground.z))return result(INVENTORY_INVALID,INVENTORY_OK);
    return result(inventory_grid_pickup_stack(stock,owner,entity,c.ground_revision,c.storage,{c.subject,c.slot},
        {c.source_revision,c.destination_revision},c.quantity,c.grid_placement,c.grid_identity),INVENTORY_OK);
}
ImmediateResult execute_grid_drop_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    float y{};if(!map_sample_walkable(m.world.map,c.x,c.z,&y)||!ground_access(m,owner,c.subject,c.x,y,c.z))return result(INVENTORY_INVALID,INVENTORY_OK);
    return result(inventory_grid_drop_instance(logistics_inventory(m.logistics),owner,c.storage,world_resolve_identity(m.world,c.grid_identity),
        {c.subject,c.slot},{c.source_revision,c.destination_revision},c.x,c.z),INVENTORY_OK);
}
ImmediateResult execute_grid_pickup_instance(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    const auto rc=grid_command_access(m,owner,c);if(rc!=INVENTORY_OK)return result(rc,INVENTORY_OK);
    auto *stock=logistics_inventory(m.logistics);const auto entity=world_resolve_identity(m.world,c.ground_identity);GroundItemView ground{};
    if(!inventory_ground_view(stock,entity,&ground))return result(INVENTORY_STALE,INVENTORY_OK);
    if(!ground_access(m,owner,c.subject,ground.x,ground.y,ground.z))return result(INVENTORY_INVALID,INVENTORY_OK);
    return result(inventory_grid_pickup_instance(stock,owner,entity,c.ground_revision,c.storage,{c.subject,c.slot},
        {c.source_revision,c.destination_revision},c.grid_placement),INVENTORY_OK);
}
InventoryStatus storage_instance_transfer(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c,bool commit){
    if(!owned_live_mover(m,owner,c.subject))return INVENTORY_OWNER;
    if(c.choice>1||c.slot==inventory_no_item||!match_storage_observable(m,owner,c.subject,c.storage)||!match_can_change_equipment(m,owner,c.subject))return INVENTORY_INVALID;
    const bool to_actor=c.choice!=0;
    const auto item=world_resolve_identity(m.world,c.grid_identity);
    return inventory_move_instance_exact(logistics_inventory(m.logistics),owner,item,
        to_actor?c.storage:c.subject,to_actor?inventory_no_item:c.slot,c.source_revision,
        to_actor?c.subject:c.storage,to_actor?c.slot:inventory_no_item,c.destination_revision,commit);
}
ImmediateResult execute_storage_instance_transfer(MatchRuntime &m,ecs::EcsEntity owner,const ImmediateCommand &c){
    return result(storage_instance_transfer(m,owner,c,true),INVENTORY_OK);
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
    {IMMEDIATE_EQUIP_INSTANCE,"match.equip_item_instance",INVENTORY_OWNER,execute_equip_instance},
    {IMMEDIATE_DROP_INSTANCE,"match.drop_item_instance",INVENTORY_OWNER,execute_drop_instance},
    {IMMEDIATE_PICKUP_INSTANCE,"match.pickup_item_instance",INVENTORY_OWNER,execute_pickup_instance},
    {IMMEDIATE_DROP_STACK,"match.drop_stack",INVENTORY_OWNER,execute_drop_stack},
    {IMMEDIATE_PICKUP_STACK,"match.pickup_stack",INVENTORY_OWNER,execute_pickup_stack},
    {IMMEDIATE_GRID_STOW,"match.grid_stow",INVENTORY_OWNER,execute_grid_stow},
    {IMMEDIATE_GRID_TAKE,"match.grid_take",INVENTORY_OWNER,execute_grid_take},
    {IMMEDIATE_GRID_REPOSITION,"match.grid_reposition",INVENTORY_OWNER,execute_grid_reposition},
    {IMMEDIATE_GRID_STOW_INSTANCE,"match.grid_stow_instance",INVENTORY_OWNER,execute_grid_stow_instance},
    {IMMEDIATE_GRID_TAKE_INSTANCE,"match.grid_take_instance",INVENTORY_OWNER,execute_grid_take_instance},
    {IMMEDIATE_GRID_REPOSITION_INSTANCE,"match.grid_reposition_instance",INVENTORY_OWNER,execute_grid_reposition_instance},
    {IMMEDIATE_GRID_DROP_STACK,"match.grid_drop_stack",INVENTORY_OWNER,execute_grid_drop_stack},
    {IMMEDIATE_GRID_PICKUP_STACK,"match.grid_pickup_stack",INVENTORY_OWNER,execute_grid_pickup_stack},
    {IMMEDIATE_GRID_DROP_INSTANCE,"match.grid_drop_instance",INVENTORY_OWNER,execute_grid_drop_instance},
    {IMMEDIATE_GRID_PICKUP_INSTANCE,"match.grid_pickup_instance",INVENTORY_OWNER,execute_grid_pickup_instance},
    {IMMEDIATE_STORAGE_INSTANCE_TRANSFER,"match.storage_instance_transfer",INVENTORY_OWNER,execute_storage_instance_transfer},
    {IMMEDIATE_GRID_TRANSFER,"match.grid_transfer",INVENTORY_OWNER,execute_grid_transfer},
    {IMMEDIATE_GRID_TRANSFER_INSTANCE,"match.grid_transfer_instance",INVENTORY_OWNER,execute_grid_transfer_instance},
    {IMMEDIATE_CANCEL_RECIPE,"match.recipe_cancel",LOGISTICS_OWNER,execute_cancel_recipe},
    {IMMEDIATE_LOOT_SLOT_INSTANCE,"match.loot_slot_instance",INVENTORY_OWNER,execute_loot_slot_instance},
    {IMMEDIATE_LOOT_GRIP,"match.loot_grip",INVENTORY_OWNER,execute_loot_grip}};
constexpr bool immediate_handlers_valid(){
    if(sizeof(immediates)/sizeof(*immediates)!=IMMEDIATE_LOOT_GRIP+1)return false;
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
LogisticsStatus match_recipe_start_status(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recipe){
    return accepts_command(&m,owner)?logistics_recipe_start_status(m.logistics,owner,building,recipe):LOGISTICS_OWNER;
}
LogisticsStatus match_recipe_start(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recipe){return LogisticsStatus(match_execute_immediate(m,owner,IMMEDIATE_RECIPE,{building,{},recipe}).native_status);}
LogisticsStatus match_recipe_cancel(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity building){return LogisticsStatus(match_execute_immediate(m,owner,IMMEDIATE_CANCEL_RECIPE,{building}).native_status);}
RecruitmentStatus match_recruitment_start(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t recruitment){return RecruitmentStatus(match_execute_immediate(m,owner,IMMEDIATE_RECRUIT,{building,{},recruitment}).native_status);}
RecruitmentStatus match_recruitment_cancel(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity building){return RecruitmentStatus(match_execute_immediate(m,owner,IMMEDIATE_CANCEL_RECRUIT,{building}).native_status);}
InventoryStatus match_equip_slot(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity storage,uint32_t slot,uint32_t resource){return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_EQUIP_SLOT,{actor,storage,resource,slot}).native_status);}
InventoryStatus match_equip_item_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t item_identity,uint32_t slot){
    if(!m)return INVENTORY_INVALID;
    const auto item=world_resolve_identity(m->world,item_identity);
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_EQUIP_INSTANCE,{actor,item,0,slot}).native_status);
}
InventoryStatus match_storage_instance_transfer(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t storage,
        uint64_t item,uint32_t slot,bool to_actor,uint64_t source_revision,uint64_t destination_revision,bool commit){
    if(!m||!accepts_command(m,owner)||slot==inventory_no_item)return INVENTORY_INVALID;
    const ImmediateCommand c{actor,world_resolve_identity(m->world,storage),uint32_t(to_actor),slot,0,0,0,source_revision,destination_revision,{},item};
    return commit?InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_STORAGE_INSTANCE_TRANSFER,c).native_status):storage_instance_transfer(*m,owner,c,false);
}
InventoryStatus match_drop_item_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t id,uint32_t slot,uint64_t revision,float x,float z){
    if(!m)return INVENTORY_INVALID;
    const auto item=world_resolve_identity(m->world,id);
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_DROP_INSTANCE,{actor,item,0,slot,x,z,0,revision,0}).native_status);
}
InventoryStatus match_pickup_item_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t id,uint32_t slot,uint64_t ground_revision,uint64_t destination_revision){
    if(!m)return INVENTORY_INVALID;
    const auto item=world_resolve_identity(m->world,id);
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_PICKUP_INSTANCE,{actor,item,0,slot,0,0,0,ground_revision,destination_revision}).native_status);
}
InventoryStatus match_drop_stack(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,InventoryEndpoint endpoint,
        ResourceAmount amount,uint64_t revision,float x,float z,ecs::EcsEntity *out,bool commit){
    if(!m||(commit&&!out))return INVENTORY_INVALID;
    if(!commit&&!accepts_command(m,owner))return INVENTORY_OWNER;
    const ImmediateCommand c{actor,{},amount.resource,0,x,z,amount.quantity,revision,0,endpoint};
    const auto r=commit?match_execute_immediate(m,owner,IMMEDIATE_DROP_STACK,c):ground_drop_stack(*m,owner,c,false);
    if(r.wrote_created)*out=r.created;
    return InventoryStatus(r.native_status);
}
InventoryStatus match_pickup_stack(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t id,InventoryEndpoint endpoint,
        uint64_t quantity,uint64_t ground_revision,uint64_t destination_revision,bool commit){
    if(!m)return INVENTORY_INVALID;
    if(!commit&&!accepts_command(m,owner))return INVENTORY_OWNER;
    const auto item=world_resolve_identity(m->world,id);
    const ImmediateCommand c{actor,item,0,0,0,0,quantity,ground_revision,destination_revision,endpoint};
    return InventoryStatus((commit?match_execute_immediate(m,owner,IMMEDIATE_PICKUP_STACK,c):ground_pickup_stack(*m,owner,c,false)).native_status);
}
InventoryStatus match_grid_stow(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint32_t grip,
        InventoryGridGesture gesture,ResourceAmount amount,StoragePlacement placement,uint64_t merge){
    if(!m)return INVENTORY_INVALID;
    const auto item=world_resolve_identity(m->world,bag);
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_STOW,{actor,item,amount.resource,grip,0,0,amount.quantity,
        gesture.body_revision,gesture.bag_revision,{},merge,placement}).native_status);
}
InventoryStatus match_grid_take(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint32_t grip,
        InventoryGridGesture gesture,uint64_t stack,uint64_t quantity){
    if(!m)return INVENTORY_INVALID;
    const auto item=world_resolve_identity(m->world,bag);
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_TAKE,{actor,item,0,grip,0,0,quantity,
        gesture.body_revision,gesture.bag_revision,{},stack,{}}).native_status);
}
InventoryStatus match_grid_reposition(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint64_t stack,uint64_t revision,StoragePlacement placement){
    if(!m)return INVENTORY_INVALID;
    const auto item=world_resolve_identity(m->world,bag);
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_REPOSITION,{actor,item,0,0,0,0,0,0,revision,{},stack,placement}).native_status);
}
namespace {
InventoryStatus match_grid_transfer_impl(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t source,uint64_t destination,uint32_t grip,
        InventoryGridTransferGesture gesture,uint64_t identity,uint64_t quantity,StoragePlacement placement,uint64_t merge,bool instance,InventoryGridMode mode){
    if(!m||!accepts_command(m,owner))return INVENTORY_OWNER;
    ImmediateCommand c{};c.subject=actor;c.storage=world_resolve_identity(m->world,source);
    c.grid_destination=world_resolve_identity(m->world,destination);c.slot=grip;c.grid_transfer=gesture;
    c.grid_identity=identity;c.quantity=quantity;c.grid_placement=placement;c.grid_merge=merge;
    if(mode==InventoryGridMode::preview)return grid_transfer(*m,owner,c,instance,mode);
    if(mode!=InventoryGridMode::commit)return INVENTORY_INVALID;
    return InventoryStatus(match_execute_immediate(m,owner,instance?IMMEDIATE_GRID_TRANSFER_INSTANCE:IMMEDIATE_GRID_TRANSFER,c).native_status);
}
}
InventoryStatus match_grid_transfer(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t source,uint64_t destination,uint32_t grip,
        InventoryGridTransferGesture gesture,uint64_t stack,uint64_t quantity,StoragePlacement placement,uint64_t merge,InventoryGridMode mode){
    return match_grid_transfer_impl(m,owner,actor,source,destination,grip,gesture,stack,quantity,placement,merge,false,mode);
}
InventoryStatus match_grid_transfer_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t source,uint64_t destination,uint32_t grip,
        InventoryGridTransferGesture gesture,uint64_t item,StoragePlacement placement,InventoryGridMode mode){
    return match_grid_transfer_impl(m,owner,actor,source,destination,grip,gesture,item,0,placement,0,true,mode);
}
InventoryStatus match_grid_stow_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint32_t slot,
        InventoryGridGesture gesture,uint64_t item,StoragePlacement placement){
    if(!m)return INVENTORY_INVALID;
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_STOW_INSTANCE,{actor,world_resolve_identity(m->world,bag),0,slot,0,0,0,
        gesture.body_revision,gesture.bag_revision,{},item,placement}).native_status);
}
InventoryStatus match_grid_take_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint32_t slot,
        InventoryGridGesture gesture,uint64_t item){
    if(!m)return INVENTORY_INVALID;
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_TAKE_INSTANCE,{actor,world_resolve_identity(m->world,bag),0,slot,0,0,0,
        gesture.body_revision,gesture.bag_revision,{},item,{}}).native_status);
}
InventoryStatus match_grid_reposition_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint64_t item,uint64_t revision,StoragePlacement placement){
    if(!m)return INVENTORY_INVALID;
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_REPOSITION_INSTANCE,{actor,world_resolve_identity(m->world,bag),0,0,0,0,0,0,revision,{},item,placement}).native_status);
}
InventoryStatus match_grid_drop_stack(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint32_t grip,
        InventoryGridGesture gesture,uint64_t stack,uint64_t quantity,float x,float z,ecs::EcsEntity *out){
    if(!m||!out)return INVENTORY_INVALID;
    const auto r=match_execute_immediate(m,owner,IMMEDIATE_GRID_DROP_STACK,{actor,world_resolve_identity(m->world,bag),0,grip,x,z,quantity,
        gesture.body_revision,gesture.bag_revision,{},stack,{}});
    if(r.wrote_created)*out=r.created;
    return InventoryStatus(r.native_status);
}
InventoryStatus match_grid_pickup_stack(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t ground,uint64_t ground_revision,
        uint64_t bag,uint32_t grip,InventoryGridGesture gesture,uint64_t quantity,StoragePlacement placement,uint64_t merge){
    if(!m)return INVENTORY_INVALID;
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_PICKUP_STACK,{actor,world_resolve_identity(m->world,bag),0,grip,0,0,quantity,
        gesture.body_revision,gesture.bag_revision,{},merge,placement,ground,ground_revision}).native_status);
}
InventoryStatus match_grid_drop_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t bag,uint32_t grip,
        InventoryGridGesture gesture,uint64_t item,float x,float z){
    if(!m)return INVENTORY_INVALID;
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_DROP_INSTANCE,{actor,world_resolve_identity(m->world,bag),0,grip,x,z,0,
        gesture.body_revision,gesture.bag_revision,{},item,{}}).native_status);
}
InventoryStatus match_grid_pickup_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t item,uint64_t ground_revision,
        uint64_t bag,uint32_t grip,InventoryGridGesture gesture,StoragePlacement placement){
    if(!m)return INVENTORY_INVALID;
    return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_GRID_PICKUP_INSTANCE,{actor,world_resolve_identity(m->world,bag),0,grip,0,0,0,
        gesture.body_revision,gesture.bag_revision,{},0,placement,item,ground_revision}).native_status);
}
InventoryStatus match_unequip_slot(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot){return InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_UNEQUIP_SLOT,{actor,{},0,slot}).native_status);}
InventoryStatus match_loot_slot_instance(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t body,uint64_t item,
        uint32_t source_slot,uint32_t destination_slot,uint64_t source_revision,uint64_t destination_revision,bool commit){
    if(!m||!accepts_command(m,owner))return INVENTORY_OWNER;
    const auto corpse=world_resolve_identity(m->world,body);
    const ImmediateCommand c{actor,corpse,0,destination_slot,0,0,0,source_revision,destination_revision,{corpse,source_slot},item};
    return commit?InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_LOOT_SLOT_INSTANCE,c).native_status):corpse_slot_transfer(*m,owner,c,true,false);
}
InventoryStatus match_loot_grip(MatchRuntime *m,ecs::EcsEntity owner,ecs::EcsEntity actor,uint64_t body,ResourceAmount amount,
        uint32_t source_slot,uint32_t destination_slot,uint64_t source_revision,uint64_t destination_revision,bool commit){
    if(!m||!accepts_command(m,owner))return INVENTORY_OWNER;
    const auto corpse=world_resolve_identity(m->world,body);
    const ImmediateCommand c{actor,corpse,amount.resource,destination_slot,0,0,amount.quantity,source_revision,destination_revision,{corpse,source_slot}};
    return commit?InventoryStatus(match_execute_immediate(m,owner,IMMEDIATE_LOOT_GRIP,c).native_status):corpse_slot_transfer(*m,owner,c,false,false);
}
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
