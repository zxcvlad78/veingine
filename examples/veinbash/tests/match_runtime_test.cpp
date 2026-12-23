#include "simulation/match/match.hpp"
#include "simulation/match/portable_order.hpp"
#include "simulation/world/world_identity.hpp"
#include "presentation/world.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/visibility.hpp"
#include "veingine/ecs/query.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace a=veingine::assets;
namespace s=veingine::scene;
namespace schema=veingine::schema;
static void check(bool valid,const char *label,const char *error=""){
    if(!valid){fprintf(stderr,"MatchRuntime: %s (%s)\n",label,error);exit(1);}
}
constexpr uint64_t step_ns=100000000;
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*20 do costs[i]=1 end
return {version=3,prefabs={
{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}},
{id='timber',components={identity={name='Timber'},item_mass={unit_mass=2}}},
{id='worker',components={inventory_capacity={units=8,mass_kg=30},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=90},motion={speed=2,radius=.2},vision={sight=16},attack={damage=100,reach=2.8,period_ns=100000000,impact_ns=100000000}}},
{id='hall',components={inventory_capacity={units=50,mass_kg=200},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=1,depth=1},vision={sight=5}}}},
map={columns=20,rows=20,cell_size=1,costs=costs,starts={{id='west',building='hall',x=-5.5,z=-5.5},{id='east',building='hall',x=5.5,z=5.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=2000000000,handling_ns=200000000,
 equipment_layouts={{prefab='worker',slots={{id='held',items={'axe'},initial='axe'}}}},
 construction_plans={},
 deposits={{id='grove',resource='timber',required_tool='axe',quantity=3,work_ns=200000000,x=-.5,z=-5.5,interact_range=1.1}},recipes={}})LUA";
const v::ContentLimits limits{4096,1<<20,4<<20,1<<16,1000000};
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key,const char *memory=nullptr,size_t bytes=0){
    a::AssetHandle h{};a::AssetInfo info{};
    check((memory?a::asset_request_memory(server,type,key,0,memory,bytes,&h):a::asset_request(server,type,key,0,&h))==a::ASSET_OK&&
          veinbash_test::wait_asset(server,h,&info,5000)&&info.state==a::ASSET_READY,key);return h;
}
struct Digest {uint64_t value{UINT64_C(14695981039346656037)};};
static void add(Digest &h,uint64_t v){for(unsigned i=0;i<8;++i){h.value=(h.value^uint8_t(v>>(i*8)))*UINT64_C(1099511628211);}}
static void fp(Digest &h,float f){uint32_t bits{};memcpy(&bits,&f,sizeof(bits));add(h,bits);}
static void dp(Digest &h,double f){uint64_t bits{};memcpy(&bits,&f,sizeof(bits));add(h,bits);}
static void ent(Digest &h,e::EcsEntity entity){add(h,entity.index);add(h,entity.generation);}
static void text(Digest &h,const char *str){for(;str&&*str;++str)add(h,uint8_t(*str));add(h,0);}
template<typename T>const T *get(const v::MatchRuntime &m,e::EcsEntity entity,e::EcsComponent component){return static_cast<const T *>(e::ecs_get_const(m.world.ecs,entity,component));}
// Canonical field-by-field state for this regression. No pointers, padding,
// observer state or raw component IDs participate in the hash.
static uint64_t digest(const v::MatchRuntime &m){
    Digest h;add(h,m.tick);add(h,e::ecs_stats(m.world.ecs).entities);add(h,v::construction_remaining(m.construction));
    for(uint32_t p=0;p<m.player_count;++p){const auto &player=m.players[p];text(h,player.id);ent(h,player.entity);
        const auto *state=get<v::Player>(m,player.entity,m.world.player);check(state,"player component");add(h,state->starting_building);ent(h,state->headquarters);
        const auto *cells=v::fog_cells(m.fog,p);check(cells,"fog cells");for(uint32_t i=0;i<v::map_cell_count(m.world.map);++i)add(h,cells[i]);}
    for(uint32_t i=0;i<v::map_cell_count(m.world.map);++i){uint16_t cost{};check(v::map_cell_cost(m.world.map,i,&cost),"map cost");add(h,cost);}
    const auto *env=static_cast<const v::EnvironmentState *>(e::ecs_get_const(m.environment.world,m.environment.entity,m.environment.component));check(env,"environment state");
    add(h,env->day_time_ns);add(h,env->weather_age_ns);add(h,env->weather_duration_ns);add(h,env->rng);add(h,env->weather_from);add(h,env->weather_to);
    auto *stock=v::logistics_inventory(m.logistics);
    for(uint32_t i=0;i<m.economy.deposit_count;++i){const auto d=v::logistics_deposit_entity(m.logistics,i);uint64_t q{};check(v::inventory_deposit_remaining(stock,d,&q),"remaining source");ent(h,d);add(h,q);}
    // Sort only in the test, so ECS storage order cannot hide a difference.
    auto *owned=static_cast<e::EcsEntity *>(calloc(m.world.max_entities,sizeof(e::EcsEntity)));check(owned,"digest scratch");uint32_t count=0;
    e::EcsQuery query{};e::EcsBatch batch{};e::EcsStatus status{};
    check(e::ecs_query_begin(m.world.ecs,{&m.world.owner,1},{},&query)==e::ECS_OK,"owner query");
    while((status=e::ecs_query_next(&query,&batch))==e::ECS_OK){check(batch.count<=m.world.max_entities-count,"owner count");memcpy(owned+count,batch.entities,size_t(batch.count)*sizeof(*owned));count+=batch.count;}
    check(status==e::ECS_END,"owner query completed");qsort(owned,count,sizeof(*owned),[](const void *a,const void *b){const auto x=static_cast<const e::EcsEntity *>(a)->index,y=static_cast<const e::EcsEntity *>(b)->index;return x<y?-1:x>y;});
    for(uint32_t i=0;i<count;++i){const auto entity=owned[i];ent(h,entity);ent(h,v::world_owner(m.world,entity));
        const auto *prefab=v::world_prefab(m.world,entity);text(h,prefab?prefab->id:nullptr);
        const auto *transform=get<s::Transform>(m,entity,m.world.scene.local);add(h,transform!=nullptr);if(transform){fp(h,transform->translation.x);fp(h,transform->translation.y);fp(h,transform->translation.z);fp(h,transform->rotation.x);fp(h,transform->rotation.y);fp(h,transform->rotation.z);fp(h,transform->rotation.w);fp(h,transform->scale.x);fp(h,transform->scale.y);fp(h,transform->scale.z);}
        const auto *hp=get<v::Health>(m,entity,m.world.health);add(h,hp!=nullptr);if(hp)fp(h,hp->hp);
        const auto *corpse=v::world_corpse(m.world,entity);add(h,corpse!=nullptr);if(corpse){add(h,corpse->death_tick);add(h,corpse->retirement_pending);}
        const auto *motion=v::world_motion(m.world,entity);add(h,motion!=nullptr);if(motion){fp(h,motion->speed);fp(h,motion->radius);}
        const auto *vision=get<v::Vision>(m,entity,m.world.vision);add(h,vision!=nullptr);if(vision)fp(h,vision->sight);
        const auto *attack=v::world_attack(m.world,entity);add(h,attack!=nullptr);if(attack){fp(h,attack->damage);fp(h,attack->reach);add(h,attack->period_ns);add(h,attack->impact_ns);}
        const auto *shape=get<v::Footprint>(m,entity,m.world.footprint);add(h,shape!=nullptr);if(shape){fp(h,shape->width);fp(h,shape->depth);fp(h,shape->foundation_max_height_delta);}
        const auto *appearance=get<v::IndividualAppearance>(m,entity,m.world.appearance);add(h,appearance!=nullptr);if(appearance){add(h,appearance->appearance_seed);add(h,appearance->appearance_code);}
        const auto *construction=get<v::ConstructionState>(m,entity,m.world.construction_state);add(h,construction!=nullptr);if(construction)add(h,construction->finished);
        const auto *move=get<v::MoveOrder>(m,entity,m.world.movement);add(h,move!=nullptr);if(move){add(h,move->route.index);add(h,move->route.generation);add(h,move->waypoint);add(h,move->state);add(h,move->detour_goal);add(h,move->destination);add(h,move->detour_steps);ent(h,move->authorized_owner);add(h,move->direct_checked);}
        v::InventoryTotals totals{};const bool has=v::inventory_totals(stock,entity,&totals);add(h,has);
        if(has){add(h,totals.units);dp(h,totals.mass_kg);add(h,totals.capacity.units);dp(h,totals.capacity.mass_kg);add(h,totals.equipped_slots);for(uint32_t r=0;r<m.world.content->resource_count;++r){uint64_t n{},reserved{};check(v::inventory_quantity(stock,entity,r,&n)&&v::inventory_equipped_quantity(stock,entity,r,&reserved),"stock digest");add(h,n);add(h,reserved);}}
        v::LogisticsTask log{};const bool has_log=v::logistics_task(m.logistics,entity,&log);add(h,has_log);if(has_log){ent(h,log.owner);ent(h,log.deposit);ent(h,log.storage);add(h,log.deposit_index);add(h,log.elapsed_ns);add(h,log.phase);add(h,log.status);add(h,log.kind);add(h,log.resource);add(h,log.requested);add(h,log.loaded);add(h,log.delivered);add(h,log.commit.tick);add(h,log.commit.amount);add(h,log.commit.kind);add(h,log.commit.depleted);}
        v::CombatTask combat{};const bool has_combat=v::combat_task(m.combat,entity,&combat);add(h,has_combat);if(has_combat){ent(h,combat.owner);ent(h,combat.target);add(h,combat.elapsed_ns);add(h,combat.retry_ns);add(h,combat.phase);add(h,combat.status);}
        v::ConstructionTask site{};const bool has_site=v::construction_task(m.construction,entity,&site);add(h,has_site);if(has_site){ent(h,site.owner);ent(h,site.worker);add(h,site.elapsed_ns);add(h,site.phase);add(h,site.status);}
        v::RecruitmentTask train{};const bool has_train=v::recruitment_task(m.recruitment,entity,&train);add(h,has_train);if(has_train){ent(h,train.owner);add(h,train.recruitment);add(h,train.elapsed_ns);add(h,train.phase);add(h,train.status);ent(h,train.spawned);}
        v::OrderView order{};const bool has_order=v::orders_view(m.orders,entity,&order);add(h,has_order);if(has_order){add(h,order.active);add(h,order.kind);add(h,order.pending);add(h,order.last);add(h,order.native_status);}
    }
    free(owned);return h.value;
}
static e::EcsEntity pose_entity(e::EcsWorld *w,const s::SceneComponents &scene,const s::Transform &pose){
    const void *values[]{&pose};e::EcsEntity out{};
    check(e::ecs_spawn_many_values(w,{&scene.local,1},values,1,&out)==e::ECS_OK,"create isolated pose", "");
    return out;
}
static void proxy_generations(){
    auto *authority=e::ecs_create({4,16,16});s::SceneComponents ids{};v::PresentationWorld p{};
    check(authority&&s::scene_register(authority,&ids)==e::ECS_OK&&
          v::presentation_create(&p,authority,ids,{4,16,16}),"proxy generation setup");
    const auto actor=pose_entity(authority,ids,{});
    e::EcsEntity proxy{};check(v::presentation_bind(p,actor,&proxy)==e::ECS_OK&&
          v::presentation_authority(p,proxy)==actor,"authority maps both ways");
    const auto child=pose_entity(p.ecs,p.scene,{});
    const s::Parent parent{proxy};
    check(e::ecs_set(p.ecs,child,p.scene.parent,&parent)==e::ECS_OK&&
          v::presentation_unbind(p,actor)!=e::ECS_OK&&s::scene_visible(p.ecs,proxy,p.scene),
          "cannot unbind with descendants and leave stale hierarchy");
    check(e::ecs_despawn(authority,actor)==e::ECS_OK&&v::presentation_sync(p)&&
          !v::presentation_authority(p,proxy).generation&&!s::scene_visible(p.ecs,proxy,p.scene),
          "stale authority masks proxy and reverse lookup");
    const auto next=pose_entity(authority,ids,{});
    e::EcsEntity next_proxy{};
    check(next.index==actor.index&&next.generation!=actor.generation&&
          v::presentation_bind(p,next,&next_proxy)==e::ECS_STALE&&!next_proxy.generation,
          "recycled authority cannot address the previous proxy");
    check(e::ecs_despawn(p.ecs,child)==e::ECS_OK&&v::presentation_unbind(p,actor)==e::ECS_OK&&
          v::presentation_bind(p,next,&next_proxy)==e::ECS_OK&&next_proxy!=proxy&&
          v::presentation_authority(p,next_proxy)==next&&!v::presentation_authority(p,proxy).generation,
          "explicit removal releases link without reviving stale handles");
    v::presentation_destroy(&p);e::ecs_destroy(authority);
}

static void portable_commands(const v::Content &content,const v::EconomyContent *economy,const v::EnvironmentConfig *weather,v::MatchConfig config){
    // Native low-level worlds can explicitly omit the index. The portable
    // API must report this, not fall back to raw ECS handles.
    char error[512]{};auto *disabled=v::match_create(&content,economy,weather,config,{},error,sizeof(error));
    check(disabled&&!v::world_identity_enabled(disabled->world)&&v::match_issue_portable(disabled,disabled->players[0].entity,{}).status==v::PORTABLE_DISABLED,"explicit portable capability disabled",error);
    v::match_destroy(disabled);
    config.world.identity_bytes=1<<20;config.actors.max_bodies=8;
    auto *a=v::match_create(&content,economy,weather,config,{},error,sizeof(error));
    auto *b=v::match_create(&content,economy,weather,config,{},error,sizeof(error));
    check(a&&b&&v::world_identity_enabled(a->world)&&v::world_identity_enabled(b->world),"identity-enabled actual matches",error);
    e::EcsEntity noise{};check(e::ecs_spawn(b->world.ecs,{&b->world.scene.local,1},&noise)==e::ECS_OK&&!e::ecs_has(b->world.ecs,noise,b->world.network_identity)&&!v::world_identity(b->world,noise),"unaddressed ECS allocation noise");
    uint32_t worker{};check(v::content_find_actor(content,"worker",&worker),"worker definition");
    e::EcsEntity actors[2][3]{};v::MatchRuntime *worlds[]{a,b};
    for(uint32_t j=0;j<2;++j){auto *m=worlds[j];const v::ActorSpawn spawns[]{
        {m->players[0].entity,worker,-4.5f,-2.5f},{m->players[1].entity,worker,-2.5f,-2.5f},{m->players[1].entity,worker,9.5f,9.5f}};
        check(v::actors_spawn(m->actors,spawns,3,actors[j])==v::ACTORS_OK,"actual portable actor publication");
        for(auto e:actors[j])check(v::logistics_register_recruited_actor(m->logistics,e)==v::INVENTORY_OK,"empty actual body ledgers");
        check(v::match_tick(m),"visibility update after spawn");
    }
    uint64_t ids[3]{};for(uint32_t i=0;i<3;++i){ids[i]=v::world_identity(a->world,actors[0][i]);
        check(ids[i]&&ids[i]==v::world_identity(b->world,actors[1][i])&&actors[0][i]!=actors[1][i]&&
              v::world_resolve_identity(a->world,ids[i])==actors[0][i]&&v::world_resolve_identity(b->world,ids[i])==actors[1][i],
              "equivalent authoritative IDs independent of local ECS allocation");}
    const schema::Schema *schemas[]{&v::portable_order_schema};auto *registry=veingine::ecsdb::database_catalog(schemas,1,sizeof(v::PortableOrderRequest));
    check(registry&&veingine::schema::registry_find(registry,v::portable_order_schema.key)&&
          !veingine::schema::registry_find(registry,"unknown.request"),"shared ECSDB stable schema registry");
    const auto *entry=veingine::schema::registry_find(registry,v::portable_order_schema.key);
    auto *wire=static_cast<uint8_t *>(malloc(entry->wire_size));check(wire,"portable test buffer");
    const auto signature=veingine::schema::schema_wire_signature(v::portable_order_schema);
    v::PortableOrderRequest request{};strcpy(request.key,"order.attack");request.actor=ids[0];request.target=ids[1];
    check(veingine::schema::registry_wire_encode(*entry,&request,wire,entry->wire_size),"canonical field encoding, not local handle bytes");
    for(uint32_t j=0;j<2;++j){auto *m=worlds[j];const auto owner=m->players[0].entity,foreign=m->players[1].entity;
        // A genuine legacy source and owned headquarters are addressed by
        // the same identity mechanism as actors, without category keys.
        const auto *player=get<v::Player>(*m,owner,m->world.player);check(player,"portable owner HQ");
        const auto worker_id=v::world_identity(m->world,m->initial_entities[0]);
        v::PortableOrderRequest gather{};strcpy(gather.key,"order.gather");gather.actor=worker_id;
        gather.source=v::world_identity(m->world,v::logistics_deposit_entity(m->logistics,0));gather.target=v::world_identity(m->world,player->headquarters);
        check(gather.source&&gather.target&&v::match_issue_portable(m,owner,gather).order.accepted==1,"actual gather uses portable source and warehouse IDs");
        v::PortableOrderRequest stop{};strcpy(stop.key,"order.stop");stop.actor=worker_id;
        check(v::match_issue_portable(m,owner,stop).order.accepted==1,"portable stop preserves actual stock");
        v::PortableOrderRequest movement{};strcpy(movement.key,"order.move");movement.actor=ids[0];movement.x=-4.5f;movement.z=-1.5f;
        check(v::match_issue_portable(m,owner,movement).order.accepted==1,"actual movement uses resolved actor");
        stop.actor=ids[0];check(v::match_issue_portable(m,owner,stop).order.accepted==1,"stop active portable route");
        auto own_attack=request;own_attack.target=worker_id;
        check(!v::match_issue_portable(m,owner,own_attack).order.accepted,"own target rejected by native combat authority");
        const auto wrong=v::match_execute_immediate_key(m,foreign,"match.unequip_slot",{actors[j][0],{},0,0});
        const auto missing=v::match_execute_immediate_key(m,owner,"unknown.action",{actors[j][0]});
        check(!wrong.accepted&&wrong.native_status==v::INVENTORY_OWNER&&!missing.accepted&&missing.native_status==UINT32_MAX,
              "registered immediate key uses same owner gate and fails closed on unknown key");
        const auto rejected=v::match_issue_portable_wire(m,foreign,signature,wire,entry->wire_size);
        check(rejected.status==v::PORTABLE_SUBMITTED&&rejected.order.status==v::ORDER_OWNER,"portable actor ownership still native authority");
        check(v::match_issue_portable_wire(m,owner,signature^1,wire,entry->wire_size).status==v::PORTABLE_INVALID&&
              v::match_issue_portable_wire(m,owner,signature,wire,entry->wire_size-1).status==v::PORTABLE_INVALID,"wrong schema or truncated payload rejected");
        auto hidden=request;hidden.target=ids[2];check(!v::match_target_visible(m,owner,actors[j][2]),"fixture hidden target");
        const auto local_hidden=v::match_issue(m,owner,actors[j],1,{v::ORDER_ATTACK,{},actors[j][2]},false);
        const auto remote_hidden=v::match_issue_portable(m,owner,hidden);
        check(remote_hidden.status==v::PORTABLE_SUBMITTED&&remote_hidden.order.status==local_hidden.status&&!remote_hidden.order.accepted,"identical actual fog policy");
        auto unknown=request;strcpy(unknown.key,"unknown.command");check(v::match_issue_portable(m,owner,unknown).status==v::PORTABLE_INVALID,"unknown stable command rejected");
        const auto accepted=v::match_issue_portable_wire(m,owner,signature,wire,entry->wire_size);
        v::CombatTask attack{};check(accepted.status==v::PORTABLE_SUBMITTED&&accepted.order.accepted==1&&
              v::combat_task(m->combat,actors[j][0],&attack)&&attack.target==actors[j][1],"real attack resolves local target exactly");
        for(uint32_t i=0;i<5&&v::world_alive(m->world,actors[j][1]);++i)check(v::match_tick(m),"actual portable combat tick");
        check(v::world_corpse(m->world,actors[j][1])&&v::world_identity(m->world,actors[j][1])==ids[1],"corpse retains the same portable identity");
        check(v::match_dispose_empty_corpse(m,foreign,actors[j][1])==v::INVENTORY_OK&&!v::world_resolve_identity(m->world,ids[1]).generation,"actual disposed target no longer resolves");
        // Failed setup cannot consume a portable ID, even if a private ECS
        // entity was allocated and its local generation later recycled.
        const v::ActorSpawn fresh{foreign,worker,-2.5f,-2.5f};unsigned prepared=0;e::EcsEntity replacement{};
        const v::ActorSpawnSetup reject{&prepared,[](void *p,e::EcsEntity){++*static_cast<unsigned *>(p);return false;},[](void *,e::EcsEntity){return true;}};
        check(v::actors_spawn_with(m->actors,fresh,reject,&replacement)==v::ACTORS_SETUP_REJECTED&&prepared==1&&!replacement.generation,"failed setup never publishes an ID");
        check(v::actors_spawn(m->actors,&fresh,1,&replacement)==v::ACTORS_OK&&v::world_identity(m->world,replacement)==ids[2]+1&&
              replacement.index==actors[j][1].index&&replacement.generation!=actors[j][1].generation&&
              !v::world_resolve_identity(m->world,ids[1]).generation,"generation reuse and failed setup leave stale ID invalid without holes");
        check(v::match_issue_portable_wire(m,owner,signature,wire,entry->wire_size).status==v::PORTABLE_UNKNOWN_ID,"stale wire cannot address recycled entity");
    }
    free(wire);veingine::ecsdb::database_destroy(registry);v::match_destroy(a);v::match_destroy(b);
    // Repeated authoritative player publication/disposal exercises bounded
    // high-water rebuild without an ever-growing history of old IDs.
    v::World churn{};check(v::world_create(&churn,&content,{{16,64,96},1<<20,1<<20}),"bounded identity churn fixture");
    uint64_t last=0;for(uint32_t i=0;i<100;++i){e::EcsEntity player{};
        check(v::world_add_player(&churn,0,&player)==e::ECS_OK&&v::world_identity(churn,player)==last+1,"monotonic published ID through index rebuild");
        const auto id=v::world_identity(churn,player);check(e::ecs_despawn(churn.ecs,player)==e::ECS_OK&&!v::world_resolve_identity(churn,id).generation,"stale index entry rejects recycled generation");last=id;}
    v::world_destroy(&churn);
}
int main(int argc,char **argv){
    proxy_generations();
    check(argc==2,"asset root");char error[512]{};v::Content content{};
    check(v::content_load(&content,scenario,sizeof(scenario)-1,limits,error,sizeof(error)),"content",error);
    auto *server=a::asset_server_create({argv[1],3,2,1,1,1024,64*1024,4*1024*1024,4096});a::AssetTypeId et{},wt{};
    check(server&&a::asset_register(server,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&a::asset_register(server,v::environment_config_loader(),&wt)==a::ASSET_OK,"CPU asset loaders");
    const auto econ=request(server,et,"match_economy.lua",economy,sizeof(economy)-1),env=request(server,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,econ,et));const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,env,wt));
    const v::MatchPlayerDef players[]{{"blue","west",true},{"orange","east",false}};
    const v::MatchSpawnDef spawns[]{{"worker",0,-3.5f,-4.5f},{"worker",1,4.5f,3.5f}};
    const v::MatchConfig config{{{128,64,96},1<<20},{8,4,1<<20,64},{128,16,1<<20},{},1<<20,1<<20,1<<20,8,4,step_ns,players,2,spawns,2};
    portable_commands(content,raw,weather,config);
    auto *headless=v::match_create(&content,raw,weather,config,{},error,sizeof(error));check(headless,"headless match",error);
    auto *observed=v::match_create(&content,raw,weather,config,{1<<20},error,sizeof(error));check(observed,"observed match",error);
    auto *dropped=v::match_create(&content,raw,weather,config,{1},error,sizeof(error));check(dropped&&dropped->dropped_frames==1,"insufficient observer budget is harmless",error);
    check(digest(*headless)==digest(*observed)&&digest(*headless)==digest(*dropped),"initial identical authority");
    v::PresentationWorld view_a{},view_b{};
    check(v::presentation_create(&view_a,observed->world.ecs,observed->world.scene,{16,24,24})&&
          v::presentation_create(&view_b,dropped->world.ecs,dropped->world.scene,{64,24,24}),
          "two views with independent presentation budgets");
    const auto allocation_noise=pose_entity(view_a.ecs,view_a.scene,{});
    const auto allocation_noise_later=pose_entity(view_a.ecs,view_a.scene,{});
    for(uint32_t i=0;i<observed->initial_count;++i){
        e::EcsEntity ignored{}; const uint32_t back=observed->initial_count-1-i;
        check(v::presentation_bind(view_a,observed->initial_entities[i],&ignored)==e::ECS_OK&&
              v::presentation_bind(view_b,dropped->initial_entities[back],&ignored)==e::ECS_OK,
              "bind same authority handles in different view order");
    }
    check(v::presentation_proxy(view_a,observed->initial_entities[0])!=
          v::presentation_proxy(view_b,dropped->initial_entities[0]),"distinct proxy allocation schedules");
    v::MatchRuntime *all[]{headless,observed,dropped};
    for(auto *m:all){
        const auto owner=m->players[1].entity;const auto before=digest(*m);e::EcsEntity out{};
        // Match gateway evaluates visibility, construction, inventory access,
        // and actual placement with the identical status inside and outside
        // the UI's scoped snapshot. Nearest legal choice remains deterministic.
        v::PlacementStatus live[400]{},cached[400]{};
        struct Preview {v::MatchRuntime *match;e::EcsEntity owner;uint32_t def;v::PlacementStatus *out;};
        Preview preview{m,owner,m->players[1].start->building,live};
        auto grid=[](void *opaque){auto &q=*static_cast<Preview *>(opaque);for(uint32_t i=0;i<400;++i){float x{},z{};
            check(v::map_cell_center(q.match->world.map,i,&x,&z),"match preview cell");
            q.out[i]=v::match_check_placement(*q.match,q.owner,q.def,x,z,true);
        }};
        grid(&preview);preview.out=cached;
        check(v::world_placement_batch(&m->world,grid,&preview)&&memcmp(live,cached,sizeof(live))==0,"authoritative match grid parity incl. fog/access");
        bool unseen=false,occupied=false,available=false;for(auto status:live){unseen|=status==v::PLACEMENT_UNSEEN;occupied|=status==v::PLACEMENT_OCCUPIED;available|=status==v::PLACEMENT_OK;}
        check(unseen&&occupied&&available,"fixture exercises hidden, occupied and legal statuses");
        const auto direct=v::placement_snap(m->world.map,4.5f,3.5f,3.f,[](void *opaque,float x,float z){const auto &q=*static_cast<Preview *>(opaque);return v::match_check_placement(*q.match,q.owner,q.def,x,z,true);},&preview);
        const auto snapped=v::match_snap_placement(*m,owner,preview.def,4.5f,3.5f,true,3.f);
        check(direct.x==snapped.x&&direct.z==snapped.z&&direct.status==snapped.status&&snapped.status==v::PLACEMENT_OK&&digest(*m)==before,"match snap parity and no authority change");
        check(v::match_place_headquarters(m,owner,4.5f,3.5f,&out)!=v::PLACEMENT_OK&&!out.generation&&digest(*m)==before,"invalid occupied placement has no side effects");
        // A setup failure is injected before footprint/HQ publication. It
        // must not change the terrain revision (even transient blockage).
        struct SetupProbe {unsigned prepared{},rolled_back{};} probe;
        const v::WorldPlacementSetup rejected{&probe,[](void *p,e::EcsEntity){++static_cast<SetupProbe *>(p)->prepared;return v::PLACEMENT_LIMIT;},
            [](void *p,e::EcsEntity){++static_cast<SetupProbe *>(p)->rolled_back;return true;}};
        const auto revision=v::map_revision(m->world.map);
        check(v::world_place_headquarters_with(&m->world,owner,5.5f,5.5f,rejected,&out)==v::PLACEMENT_LIMIT&&
              probe.prepared==1&&probe.rolled_back==1&&!out.generation&&v::map_revision(m->world.map)==revision&&digest(*m)==before,
              "prepublication initializer failure leaves authority unchanged");
        check(v::match_place_headquarters(m,owner,5.5f,5.5f,&out)==v::PLACEMENT_OK&&out.generation,"valid retry of manual headquarters");
        const auto blue=m->players[0].entity;const auto *p=get<v::Player>(*m,blue,m->world.player);check(p&&p->headquarters.generation,"authored automatic headquarters");
        const auto worker=m->initial_entities[0],source=v::logistics_deposit_entity(m->logistics,0);
        const auto initial_stock=digest(*m);
        check(v::match_can_change_equipment(*m,blue,worker)&&!v::match_can_change_equipment(*m,owner,worker)&&
              v::match_unequip_slot(m,owner,worker,0)==v::INVENTORY_OWNER&&digest(*m)==initial_stock,
              "immediate equipment actions reject foreign actor without mutation");
        v::OrderCommand gather{v::ORDER_GATHER,source,p->headquarters};
        check(v::match_issue(m,blue,&worker,1,gather,false).accepted==1,"physical gather order");
        const auto active=digest(*m);
        check(!v::match_can_change_equipment(*m,blue,worker)&&v::match_unequip_slot(m,blue,worker,0)!=v::INVENTORY_OK&&
              v::match_retry_logistics(m,blue,worker)==v::LOGISTICS_INTERRUPTED&&digest(*m)==active,
              "immediate action cannot override executing orders");
        v::OrderCommand move{v::ORDER_MOVE,{},{},{},-6.5f,-3.5f};
        check(v::match_issue(m,blue,&worker,1,move,true).accepted==1,"queued move after gather");
        check(!v::match_issue(m,owner,&worker,1,move,false).accepted,"foreign order rejected");
    }
    bool extraction=false,delivery=false;uint32_t timber{};check(v::content_find_resource(content,"timber",&timber),"timber definition");
    for(uint32_t i=0;i<220;++i){
        for(auto *m:all)check(v::match_tick(m),"authoritative fixed tick");
        check(v::presentation_sync(view_a)&&s::hierarchy_update(view_a.hierarchy,view_a.ecs,view_a.scene)==s::HIERARCHY_OK,
              "sync first presentation");
        if(i%3==0)check(v::presentation_sync(view_b),"independent second presentation cadence");
        if(i==2)check(e::ecs_despawn(view_a.ecs,allocation_noise)==e::ECS_OK,"drop view-only entity");
        if(i==5)check(e::ecs_despawn(view_a.ecs,allocation_noise_later)==e::ECS_OK,"drop other view-only entity");
        const auto actor=observed->initial_entities[0];
        const auto proxy=v::presentation_proxy(view_a,actor);
        const auto *actual=static_cast<const s::GlobalTransform *>(e::ecs_get_const(view_a.ecs,proxy,view_a.scene.global));
        const auto *authority=get<s::Transform>(*observed,actor,observed->world.scene.local);
        check(actual&&authority&&actual->matrix.values[12]==authority->translation.x&&
              actual->matrix.values[14]==authority->translation.z,"view world follows authority pose");
        const auto expected=digest(*headless);
        check(expected==digest(*observed)&&expected==digest(*dropped),
              "headless/observed/dropped observer and differing proxy allocations preserve authority IDs and digest");
        if(const auto *event=v::match_actor_frame(*observed,observed->initial_entities[0])){
            if(event->commit.amount&&event->commit.tick==v::logistics_tick_id(observed->logistics)){
                extraction|=event->commit.kind==v::LOGISTICS_COMMIT_EXTRACT;delivery|=event->commit.kind==v::LOGISTICS_COMMIT_DROP;}
        }
    }
    const auto *blue=get<v::Player>(*headless,headless->players[0].entity,headless->world.player);uint64_t delivered{};
    check(extraction&&delivery&&blue&&v::inventory_quantity(v::logistics_inventory(headless->logistics),blue->headquarters,timber,&delivered)&&delivered==3,"actual extraction and delivery journal survives queue dispatch");
    v::presentation_destroy(&view_a);v::presentation_destroy(&view_b);
    for(auto *m:all){check(v::inventory_integrity(v::logistics_inventory(m->logistics)),"inventory integrity");v::match_destroy(m);}
    // A kill in the current fixed tick must revoke the scout's sole sight
    // before orders or the client can use the completed match state.
    const v::MatchSpawnDef duel_spawns[]{{"worker",0,-3.5f,-4.5f},{"worker",1,-1.5f,-4.5f}};
    auto duel_config=config;duel_config.spawns=duel_spawns;duel_config.spawn_count=2;
    duel_config.actors.max_actors=2;duel_config.actors.max_bodies=3;
    auto *duel=v::match_create(&content,raw,weather,duel_config,{1<<20},error,sizeof(error));check(duel,"scout duel",error);
    const auto scout=duel->initial_entities[0],attacker=duel->initial_entities[1];
    const auto scout_owner=duel->players[0].entity,enemy_owner=duel->players[1].entity;
    constexpr float sight_x=2.5f,sight_z=-4.5f;
    check(v::match_visible(*duel,scout_owner,sight_x,sight_z),"scout reveals beyond HQ sight");
    const auto original=*get<s::Transform>(*duel,scout,duel->world.scene.local);
    const auto appearance=*get<v::IndividualAppearance>(*duel,scout,duel->world.appearance);
    check(v::match_issue(duel,scout_owner,&scout,1,{v::ORDER_MOVE,{},{},{},-7.5f,-4.5f},false).accepted==1&&
          v::match_issue(duel,scout_owner,&scout,1,{v::ORDER_MOVE,{},{},{},-8.5f,-4.5f},true).accepted==1,
          "victim has real active and queued commands");
    check(v::match_issue(duel,enemy_owner,&attacker,1,{v::ORDER_ATTACK,{},scout},false).accepted==1,"duel attack assigned");
    check(v::match_tick(duel)&&v::world_health(duel->world,scout)>0&&v::match_visible(*duel,scout_owner,sight_x,sight_z),"windup preserves sight");
    check(v::match_tick(duel)&&!v::world_alive(duel->world,scout)&&
          !v::match_visible(*duel,scout_owner,sight_x,sight_z)&&
          v::fog_point(duel->fog,duel->world,0,sight_x,sight_z)==v::FOG_EXPLORED,
          "lethal impact revokes exclusive sight in same tick, preserves explored history");
    const auto *lethal=v::match_actor_frame(*duel,attacker);
    v::CombatTask observed_hit{};
    check(lethal&&lethal->combat_hits==1&&lethal->combat_target==scout&&
          v::match_observed_combat(duel,duel->combat,attacker,&observed_hit)&&
          observed_hit.committed_hits==1&&observed_hit.elapsed_ns==v::world_attack(duel->world,attacker)->impact_ns,
          "lethal impact journal survives terminal task finalization and period wrap");
    auto *stock=v::logistics_inventory(duel->logistics);uint32_t axe{};v::InventoryTotals dead_stock{};
    check(v::content_find_resource(content,"axe",&axe)&&e::ecs_alive(duel->world.ecs,scout)&&
          v::world_corpse(duel->world,scout)&&v::world_corpse(duel->world,scout)->death_tick==duel->tick&&
          !v::world_corpse(duel->world,scout)->retirement_pending&&!e::ecs_has(duel->world.ecs,scout,duel->world.motion)&&
          !e::ecs_has(duel->world.ecs,scout,duel->world.movement)&&v::world_owner(duel->world,scout)==scout_owner&&
          get<v::IndividualAppearance>(*duel,scout,duel->world.appearance)->appearance_seed==appearance.appearance_seed&&
          v::inventory_totals(stock,scout,&dead_stock)&&dead_stock.units==1&&dead_stock.equipped_slots==1&&
          v::inventory_has_equipped(stock,scout,axe),"same retained body, equipment and appearance, no live movement");
    v::OrderView old_order{};v::LogisticsTask old_work{};v::CombatTask old_combat{};
    check(!v::orders_view(duel->orders,scout,&old_order)&&!v::logistics_task(duel->logistics,scout,&old_work)&&
          !v::combat_task(duel->combat,scout,&old_combat)&&v::actors_stats(duel->actors).actors==1&&
          v::actors_stats(duel->actors).bodies==2&&v::actors_stats(duel->actors).corpses==1&&
          !v::match_issue(duel,scout_owner,&scout,1,{v::ORDER_STOP},false).accepted&&
          v::match_dispose_empty_corpse(duel,enemy_owner,scout)==v::INVENTORY_OWNER&&
          v::match_dispose_empty_corpse(duel,scout_owner,scout)==v::INVENTORY_NOT_EMPTY,
          "death retires FIFO/task and live quota; stock cannot disappear by disposal");
    const auto death_pos=*get<s::Transform>(*duel,scout,duel->world.scene.local);
    const v::ActorSpawn spawn{scout_owner,0,death_pos.translation.x,death_pos.translation.z};
    e::EcsEntity replacement{};
    check(v::actors_spawn(duel->actors,&spawn,1,&replacement)==v::ACTORS_OK&&
          v::logistics_register_recruited_actor(duel->logistics,replacement)==v::INVENTORY_OK&&
          v::actors_stats(duel->actors).actors==2&&v::actors_stats(duel->actors).bodies==3,
          "dead body does not occupy live quota or navigation collision");
    check(v::match_tick(duel),"new live body contributes actual sight");
    check(!v::match_actor_frame(*duel,attacker)||!v::match_actor_frame(*duel,attacker)->combat_hits,
          "next tick never replays the previous lethal impact");
    check(v::match_issue(duel,scout_owner,&replacement,1,{v::ORDER_ATTACK,{},attacker},false).accepted==1&&
          v::match_issue(duel,enemy_owner,&attacker,1,{v::ORDER_ATTACK,{},replacement},false).accepted==1,
          "mutual lethal attacks accepted even when persistent body budget full");
    for(uint32_t i=0;i<5&&v::actors_stats(duel->actors).actors;++i)check(v::match_tick(duel),"mutual kill full budget");
    check(v::actors_stats(duel->actors).actors==0&&v::actors_stats(duel->actors).bodies==3&&
          v::actors_stats(duel->actors).corpses==3&&v::world_corpse(duel->world,replacement)&&v::world_corpse(duel->world,attacker),
          "full body budget never prevents legitimate deaths");
    const auto *mutual_a=v::match_actor_frame(*duel,attacker),*mutual_b=v::match_actor_frame(*duel,replacement);
    check(mutual_a&&mutual_b&&mutual_a->combat_hits==1&&mutual_b->combat_hits==1&&
          mutual_a->combat_target==replacement&&mutual_b->combat_target==attacker,
          "both mutually lethal committed strikes survive retirement in the same journal");
    check(v::match_tick(duel)&&!v::match_actor_frame(*duel,attacker)&&!v::match_actor_frame(*duel,replacement),
          "retired actors cannot replay mutual impacts");
    unsigned prepared=0;
    const v::ActorSpawnSetup setup{&prepared,[](void *p,e::EcsEntity){++*static_cast<unsigned *>(p);return true;},[](void *,e::EcsEntity){return true;}};
    e::EcsEntity blocked{};
    check(v::actors_spawn_with(duel->actors,spawn,setup,&blocked)==v::ACTORS_LIMIT&&!prepared&&!blocked.generation&&
          v::inventory_integrity(stock),"body limit rejects before any payment/setup");
    check(v::match_dispose_empty_corpse(duel,scout_owner,replacement)==v::INVENTORY_OK&&!e::ecs_alive(duel->world.ecs,replacement)&&
          v::actors_stats(duel->actors).bodies==2&&v::actors_spawn(duel->actors,&spawn,1,&blocked)==v::ACTORS_OK&&
          v::logistics_register_recruited_actor(duel->logistics,blocked)==v::INVENTORY_OK&&v::inventory_integrity(stock)&&
          v::world_corpse(duel->world,scout)&&v::inventory_has_equipped(stock,scout,axe),
          "explicit empty corpse disposal frees retained capacity, stocked bodies survive unchanged");
    check(original.translation.y==death_pos.translation.y,"death does not invent an authoritative body elevation");
    v::match_destroy(duel);
    // Actual near/dead/visible cross-owner loot, preserving source and
    // destination reservations until all destination checks have passed.
    duel_config.corpse_loot_range=1.f;
    duel=v::match_create(&content,raw,weather,duel_config,{},error,sizeof(error));check(duel,"loot duel",error);
    const auto victim=duel->initial_entities[0],looter=duel->initial_entities[1];
    const auto former=duel->players[0].entity,taker=duel->players[1].entity;
    stock=v::logistics_inventory(duel->logistics);
    check(v::match_loot_corpse(duel,taker,looter,victim,{axe,1},0)==v::INVENTORY_INVALID&&
          v::match_issue(duel,taker,&looter,1,{v::ORDER_ATTACK,{},victim},false).accepted==1,"living target cannot be looted");
    for(uint32_t i=0;i<5&&v::world_alive(duel->world,victim);++i)check(v::match_tick(duel),"actual lethal attack");
    const auto *corpse_pos=get<s::Transform>(*duel,victim,duel->world.scene.local);
    check(corpse_pos&&v::world_corpse(duel->world,victim)&&
          v::match_loot_corpse(duel,former,looter,victim,{axe,1},0)==v::INVENTORY_OWNER&&
          v::match_loot_corpse(duel,taker,looter,victim,{axe,1},0)==v::INVENTORY_INVALID,
          "foreign actor and remote corpse loot rejected");
    const auto position=corpse_pos->translation;
    check(v::match_issue(duel,taker,&looter,1,{v::ORDER_MOVE,{},{},{},position.x,position.z},false).accepted==1,
          "walk physically to retained body");
    for(uint32_t i=0;i<100&&!v::match_can_change_equipment(*duel,taker,looter);++i)check(v::match_tick(duel),"loot approach tick");
    check(v::match_can_change_equipment(*duel,taker,looter)&&v::match_visible(*duel,taker,position.x,position.z),"stationary visible body");
    const auto cap=*v::world_inventory_capacity(duel->world,looter);
    const v::InventoryCapacity full{1,cap.mass_kg};
    check(e::ecs_set(duel->world.ecs,looter,duel->world.inventory_capacity,&full)==e::ECS_OK&&
          v::match_loot_corpse(duel,taker,looter,victim,{axe,1},0)==v::INVENTORY_CAPACITY&&
          v::inventory_has_equipped(stock,victim,axe)&&v::inventory_has_equipped(stock,looter,axe),
          "full recipient rejects before releasing corpse equipment reservation");
    check(e::ecs_set(duel->world.ecs,looter,duel->world.inventory_capacity,&cap)==e::ECS_OK&&
          v::match_loot_corpse(duel,taker,looter,victim,{axe,1})==v::INVENTORY_TOOL&&
          v::match_loot_corpse(duel,taker,looter,victim,{axe,1},1)==v::INVENTORY_TOOL&&
          v::match_loot_corpse(duel,taker,looter,victim,{axe,1},0)==v::INVENTORY_OK,
          "explicit exact occupied slot removes one preserved item; no automatic equip");
    uint64_t victim_qty{},looter_qty{},reserved{};
    check(v::inventory_quantity(stock,victim,axe,&victim_qty)&&!victim_qty&&
          v::inventory_quantity(stock,looter,axe,&looter_qty)&&looter_qty==2&&
          v::inventory_equipped_quantity(stock,looter,axe,&reserved)&&reserved==1&&
          v::inventory_integrity(stock)&&v::match_dispose_empty_corpse(duel,former,victim)==v::INVENTORY_OK&&
          !e::ecs_alive(duel->world.ecs,victim)&&v::match_loot_corpse(duel,taker,looter,victim,{axe,1},0)==v::INVENTORY_INVALID,
          "two actual items conserved and stale disposed corpse handle cannot be reused");
    v::match_destroy(duel);
    a::asset_server_destroy(server);v::content_destroy(&content);
    puts("MatchRuntime: CPU-only deterministic authority, explicit deployment, placement rollback preflight, actual gather/drop and observation failure independence PASS");
}
