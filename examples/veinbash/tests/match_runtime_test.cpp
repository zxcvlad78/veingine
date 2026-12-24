#include "simulation/match/match.hpp"
#include "content/match_config.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "simulation/match/match_checkpoint.hpp"
#include "simulation/match/match_save.hpp"
#include <unistd.h>
#include "simulation/match/match_world_checkpoint.hpp"
#include "simulation/world/world_save_links.hpp"
#include "simulation/actors/movement_checkpoint.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/schema/asset.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/economy/construction_checkpoint.hpp"
#include "simulation/economy/recruitment_checkpoint.hpp"
#include "simulation/combat_checkpoint.hpp"
#include "simulation/order_checkpoint.hpp"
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
#include <sys/resource.h>
#include <time.h>
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace a=veingine::assets;
namespace s=veingine::scene;
namespace schema=veingine::schema;
static void check(bool valid,const char *label,const char *error=""){
    if(!valid){fprintf(stderr,"MatchRuntime: %s (%s)\n",label,error);exit(1);}
}
constexpr uint64_t step_ns=100000000;
// Mod data has no corresponding native C++ payload declaration. The typed
// SchemaFile loader owns both default bytes and layout.
constexpr char mod_schema[]="veingine-schema\t2\ncomponent\tmod.skill\tSkill\tsparse\toptional\n"
    "field\tscore\tScore\tf32\t0\nfield\trank\tRank\tu32\t7\nfield\ttitle\tTitle\ttext:32\tNovice\nend\n"
    "component\tmod.marker\tMarker\tarchetype\toptional\nrequire\tmod.skill\nrequire\tmod.passive\nend\n"
    "component\tmod.passive\tPassive\tsparse\toptional\nfield\tvalue\tValue\tu32\t11\nend\n";
constexpr char scenario[]=R"LUA(
local costs={} for i=1,20*20 do costs[i]=1 end
return {version=3,prefabs={
{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}},
{id='timber',components={identity={name='Timber'},item_mass={unit_mass=2}}},
{id='board',components={identity={name='Board'},item_mass={unit_mass=1}}},
{id='worker',components={inventory_capacity={units=8,mass_kg=30},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=90},motion={speed=2,radius=.2},vision={sight=16},attack={damage=100,reach=2.8,period_ns=100000000,impact_ns=100000000},['mod.skill']={score=3.25},['mod.marker']={}}},
{id='hall',components={inventory_capacity={units=50,mass_kg=200},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=1,depth=1},vision={sight=5}}},
{id='mill',components={inventory_capacity={units=50,mass_kg=200},interaction_access={offset_x=-1,offset_z=0,range=1.1},identity={name='Mill'},mesh={key='mill.mesh'},health={hp=100},footprint={width=1,depth=1}}}},
map={columns=20,rows=20,cell_size=1,costs=costs,starts={{id='west',building='hall',x=-5.5,z=-5.5},{id='east',building='hall',x=5.5,z=5.5}}}}
)LUA";
constexpr char economy[]=R"LUA(return {version=2,blocked_retry_ns=2000000000,handling_ns=200000000,
 equipment_layouts={{prefab='worker',slots={{id='held',items={'axe'},initial='axe'}}}},
 construction_plans={{prefab='mill',construction={duration_ns=2000000000,inputs={{resource='timber',quantity=1}}}}},
 deposits={{id='grove',resource='timber',required_tool='axe',quantity=3,work_ns=200000000,x=-.5,z=-5.5,interact_range=1.1}},recipes={{id='cut',building='hall',duration_ns=2000000000,inputs={{resource='timber',quantity=1}},outputs={{resource='board',quantity=1}}}}, recruitments={{id='train',building='hall',actor='worker',duration_ns=2000000000,inputs={{resource='timber',quantity=1}}}}})LUA";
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
        const auto *state=get<v::Player>(m,player.entity,m.world.player);check(state,"player component");add(h,state->starting_building);ent(h,state->headquarters);add(h,state->headquarters_placed);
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
static bool mod_skill(const v::MatchRuntime &m,e::EcsEntity actor,const char *expected){
    const auto *binding=veingine::ecsdb::database_find(m.world.prefab_database,"mod.skill");
    const auto *marker=veingine::ecsdb::database_find(m.world.prefab_database,"mod.marker");
    const auto *passive=veingine::ecsdb::database_find(m.world.prefab_database,"mod.passive");
    if(!binding||!marker||!passive||!e::ecs_has(m.world.ecs,actor,marker->component))return false;
    const auto *payload=e::ecs_get_const(m.world.ecs,actor,binding->component);
    if(!payload||binding->schema->property_count!=3)return false;
    char value[64]{};
    const auto *passive_payload=e::ecs_get_const(m.world.ecs,actor,passive->component);
    if(!passive_payload||!schema::property_format(passive->schema->properties[0],passive_payload,value,sizeof(value))||strcmp(value,"11"))return false;
    return schema::property_format(binding->schema->properties[0],payload,value,sizeof(value))&&!strcmp(value,expected)&&
        schema::property_format(binding->schema->properties[1],payload,value,sizeof(value))&&!strcmp(value,"7")&&
        schema::property_format(binding->schema->properties[2],payload,value,sizeof(value))&&!strcmp(value,"Novice");
}
static void match_checkpoint_test(const v::Content &content,const v::EconomyContent *economy,const v::EnvironmentConfig *weather,v::MatchConfig config){
    char error[512]{};
    check(!v::match_create_checkpoint_candidate(&content,economy,weather,config,{},error,sizeof(error)),"restore requires portable identity index");
    config.world.identity_bytes=1<<20;
    auto *a=v::match_create(&content,economy,weather,config,{},error,sizeof(error));
    auto *b=v::match_create_checkpoint_candidate(&content,economy,weather,config,{1<<20},error,sizeof(error));
    check(a&&b&&b->restoring&&!b->initial_count&&!b->initial_entities&&!b->fog&&!v::logistics_bootstrap_finished(b->logistics)&&
          !v::match_tick(b)&&!b->tick&&v::actors_stats(b->actors).actors==0,"actual paused empty candidate no normal bootstrap");
    for(uint32_t i=0;i<b->player_count;++i){const auto *player=get<v::Player>(*b,b->players[i].entity,b->world.player);
        check(player&&!player->headquarters.generation&&!player->headquarters_placed,"no candidate HQ grant");}
    e::EcsEntity invalid{};check(v::match_place_headquarters(b,b->players[0].entity,-5.5f,-5.5f,&invalid)!=v::PLACEMENT_OK,"candidate command blocked");
    const auto actor=a->initial_entities[0],owner=a->players[0].entity,dep=v::logistics_deposit_entity(a->logistics,0);
    const auto hq=get<v::Player>(*a,owner,a->world.player)->headquarters;
    check(mod_skill(*a,actor,"3.25"),"authored mod value, omitted defaults and tag on live prefab actor");
    const auto *skill_binding=veingine::ecsdb::database_find(a->world.prefab_database,"mod.skill");
    auto *skill=e::ecs_get(a->world.ecs,actor,skill_binding->component);
    check(schema::property_parse(skill_binding->schema->properties[0],skill,"8.5"),"reflected custom runtime mutation");
    check(v::match_issue(a,owner,&actor,1,{v::ORDER_GATHER,dep,hq},false).accepted==1&&
          v::match_issue(a,owner,&actor,1,{v::ORDER_MOVE,{},{},{},-2.5f,-2.5f},true).accepted==1,"actual live match gather FIFO");
    for(unsigned i=0;i<5;++i)check(v::match_tick(a),"source actual fixed ticks");
    v::MatchCheckpointHeader header{};v::MatchCheckpointPlayer players[2]{};
    check(v::match_checkpoint_collect(*a,&header,players,2)&&header.tick==5&&header.step_ns==step_ns,"match clock and roster capture");
    // Make a different local allocation order without inventing gameplay
    // state: reserve and release an unaddressed scratch entity.
    e::EcsEntity noise{};check(e::ecs_spawn(b->world.ecs,{},&noise)==e::ECS_OK&&e::ecs_despawn(b->world.ecs,noise)==e::ECS_OK,"candidate local handle generation shift");
    v::MatchWorldEntityRow world_rows[128]{};veingine::ecsdb::SnapshotEntity source_ids[128]{};
    uint16_t costs[400]{};uint8_t world_wire[65536]{};uint32_t sn{};uint64_t issued{};size_t world_bytes{};
    constexpr uint64_t fingerprint=UINT64_C(0x5ca7a1); // fixture's exact immutable authored content contract
    check(v::match_world_checkpoint_capture(*a,fingerprint,world_rows,source_ids,128,&sn,&issued,costs,400,
          world_wire,sizeof(world_wire),&world_bytes,1<<20),"generic ECSDB exact world composition capture");
    v::WorldSaveLink links[128]{};uint32_t lc{};
    check(v::world_save_links_collect(a->world,links,128,&lc),"portable actual owner links");
    check(v::match_world_checkpoint_restore(*b,fingerprint,header.tick,world_rows,sn,issued,links,lc,players,2,costs,400,world_wire,world_bytes,1<<20),
          "generic ECSDB exact dynamic world composition restore");
    e::EcsEntity rebuilt[2]{};
    for(uint32_t i=0;i<a->initial_count;++i)rebuilt[i]=v::world_resolve_identity(b->world,v::world_identity(a->world,a->initial_entities[i]));
    check(mod_skill(*b,rebuilt[0],"8.5")&&mod_skill(*b,rebuilt[1],"3.25"),"ECSDB world snapshot preserves actual custom sparse values/tag/defaults");
    check(rebuilt[0].generation&&rebuilt[1].generation&&(rebuilt[0]!=a->initial_entities[0]||v::world_resolve_identity(b->world,v::world_identity(a->world,hq))!=hq),"generic dynamic entity handles differ");
    for(uint32_t i=0;i<a->player_count;++i){const auto *p=get<v::Player>(*a,a->players[i].entity,a->world.player);
        if(p->headquarters.generation)check(v::logistics_checkpoint_attach_inventory(b->logistics,v::world_resolve_identity(b->world,v::world_identity(a->world,p->headquarters)))==v::INVENTORY_OK,"actual empty HQ inventory");}
    for(uint32_t i=0;i<a->initial_count;++i)check(v::logistics_checkpoint_attach_inventory(b->logistics,rebuilt[i])==v::INVENTORY_OK,"actual empty actor layout");
    const auto provisional0=b->players[0].entity,provisional1=b->players[1].entity;
    v::InventoryCheckpointRow stock[64]{};v::MovementCheckpointRow movement[16]{};v::LogisticsCheckpointRow tasks[16]{};v::RecipeCheckpointRow recipes[8]{};
    v::ConstructionCheckpointRow sites[8]{};v::RecruitmentCheckpointRow recruit[8]{};v::CombatCheckpointRow combat[8]{};v::OrderCheckpointRow orders[16]{};
    uint32_t sc{},mc{},tc{},rc{},bc{},remaining{},nc{},cc{},oc{};uint64_t serial{},saved_tick{},ticket{};
    v::EnvironmentState env{};
    check(v::inventory_checkpoint_collect(v::logistics_inventory(a->logistics),a->world,stock,64,&sc)&&
          v::movement_checkpoint_collect(a->actors,movement,16,&mc,&serial)&&
          v::logistics_checkpoint_collect(a->logistics,tasks,16,&tc,recipes,8,&rc,&saved_tick)&&tc==1&&
          v::construction_checkpoint_collect(a->construction,sites,8,&bc,&remaining)&&
          v::recruitment_checkpoint_collect(a->recruitment,recruit,8,&nc)&&v::combat_checkpoint_collect(a->combat,combat,8,&cc)&&
          v::order_checkpoint_collect(a->orders,orders,16,&oc,&ticket)&&v::environment_checkpoint_capture(a->environment,&env),"all actual fixture subsystem sections captured");
    v::FogCheckpointRow fog_rows[2]{};uint8_t fog_bits[4096]{};uint32_t fog_count{};size_t fog_size{};
    check(v::fog_checkpoint_size(a->fog,&fog_count,&fog_size)&&fog_count==2&&fog_size<=sizeof(fog_bits)&&
          v::fog_checkpoint_capture(a->fog,a->world,fog_rows,fog_count,fog_bits,fog_size),"actual fog history");
    check(v::inventory_checkpoint_restore(v::logistics_inventory(b->logistics),b->world,stock,sc,1<<20)&&
          v::movement_checkpoint_restore(b->actors,movement,mc,serial,1<<20)&&
          v::logistics_checkpoint_restore(b->logistics,tasks,tc,recipes,rc,saved_tick,1<<20)&&
          v::construction_checkpoint_restore(b->construction,sites,bc,remaining,1<<20)&&
          v::recruitment_checkpoint_restore(b->recruitment,recruit,nc,1<<20)&&v::combat_checkpoint_restore(b->combat,combat,cc,1<<20)&&
          v::order_checkpoint_restore(b->orders,orders,oc,ticket,1<<20)&&v::environment_checkpoint_restore(b->environment,env),"restore actual prerequisite sections");
    auto bad=header;++bad.tick;
    check(!v::match_checkpoint_restore_metadata(*b,bad,players,2,config.fog_bytes,1<<20)&&!b->tick&&!b->fog,"inconsistent logistics and match clock rejected");
    auto player=players[1];players[1].entity=players[0].entity;
    check(!v::match_checkpoint_restore_metadata(*b,header,players,2,config.fog_bytes,1<<20)&&!b->tick&&!b->fog,"duplicate stable player rejected");
    players[1]=player;
    strcpy(players[1].start,"bogus");
    check(!v::match_checkpoint_restore_metadata(*b,header,players,2,config.fog_bytes,1<<20)&&!b->tick&&!b->fog,"unknown authored start rejected");
    players[1]=player;
    check(v::match_checkpoint_restore_metadata(*b,header,players,2,config.fog_bytes,1<<20)&&
          b->players[0].entity==provisional0&&b->players[1].entity==provisional1&&b->tick==a->tick&&
          v::fog_checkpoint_restore(b->fog,b->world,v::environment_sample(b->environment)->tone.sight,fog_rows,2,fog_bits,fog_size),
          "actual metadata/owner lookup/fog bind through stable identities");
    uint32_t owner_slot{};check(v::match_player_index(*b,provisional0,&owner_slot)&&owner_slot==0&&
          v::world_owner(b->world,rebuilt[0])==provisional0&&!v::match_tick(b)&&b->tick==header.tick&&b->restoring,
          "candidate has actual remapped authority but stays private/paused");
    // Actual portable disk publication; the prior private fixture verifies
    // individual prerequisite validation separately.
    char path[]="/tmp/veinbash-match-save-XXXXXX";const int fd=mkstemp(path);
    check(fd>=0&&close(fd)==0&&unlink(path)==0,"private save test path");
    const v::MatchSaveLimits save_limits{8<<20,8<<20,4096};
    check(v::match_save_file(*a,path,fingerprint,save_limits,true)==v::MATCH_SAVE_OK&&
          v::match_save_file(*a,path,fingerprint,save_limits,true)==v::MATCH_SAVE_IO,"actual atomic save/no clobber");
    auto *previous=b;
    check(v::match_load_file(&b,path,fingerprint^1,save_limits,&content,economy,weather,config)==v::MATCH_SAVE_INVALID&&b==previous&&b->restoring,"wrong source never publishes");
    check(v::match_load_file(&b,path,fingerprint,save_limits,&content,economy,weather,config,{1<<20})==v::MATCH_SAVE_OK&&
          b!=previous&&!b->restoring&&b->tick==a->tick,"actual file publishes complete candidate");
    for(uint32_t i=0;i<a->initial_count;++i)rebuilt[i]=v::world_resolve_identity(b->world,v::world_identity(a->world,a->initial_entities[i]));
    check(mod_skill(*b,rebuilt[0],"8.5")&&mod_skill(*b,rebuilt[1],"3.25"),"actual disk MatchSave preserves mod-defined custom fields without native payload or codec");
    puts("Mod schema: AssetServer pinned typed file -> Lua prefab -> live sparse component and tag -> actual MatchSave reload (8.5 / 3.25, default rank/title and required passive value 11).");
    FILE *file=fopen(path,"r+b");check(file&&fseek(file,0,SEEK_END)==0,"corruption fixture");
    const auto length=ftell(file);check(length>48&&fseek(file,0,SEEK_SET)==0,"file envelope exists");
    auto *data=static_cast<uint8_t *>(malloc(size_t(length)));check(data&&fread(data,1,size_t(length),file)==size_t(length)&&fclose(file)==0,"inspect actual checkpoint bytes");
    auto write_bad=[&](size_t n){FILE *f=fopen(path,"wb");check(f&&fwrite(data,1,n,f)==n&&fclose(f)==0,"write only private malformed fixture");};
    auto get64=[](const uint8_t *p){return uint64_t(veingine::assets::read_u32_le(p))|(uint64_t(veingine::assets::read_u32_le(p+4))<<32);};
    auto put64=[](uint8_t *p,uint64_t value){veingine::assets::write_u32_le(p,uint32_t(value));veingine::assets::write_u32_le(p+4,uint32_t(value>>32));};
    const auto reject=[&](const char *why){
        auto *old=b;check(v::match_load_file(&b,path,fingerprint,save_limits,&content,economy,weather,config)==v::MATCH_SAVE_INVALID&&b==old&&b->tick==a->tick,why);
    };
    data[length-1]^=1;write_bad(size_t(length));reject("bad CRC never replaces live match");data[length-1]^=1;
    const auto ver=veingine::assets::read_u32_le(data+8);veingine::assets::write_u32_le(data+8,ver-1);write_bad(size_t(length));reject("unimplemented backward format rejected");veingine::assets::write_u32_le(data+8,ver);
    write_bad(size_t(length)-1);reject("truncation rejected");
    // Remove the marker of an actual empty HQ, with valid schema and updated
    // complete checksum/length. The independently rebuilt native capability
    // must detect the missing inventory section row before publication.
    const uint64_t hq_id=v::world_identity(a->world,hq);v::InventoryTotals empty{};
    check(v::inventory_totals(v::logistics_inventory(a->logistics),hq,&empty)&&!empty.units,"empty inventory fixture");
    size_t off=48;const uint64_t sig=schema::schema_wire_signature(v::inventory_checkpoint_schema);
    size_t width{};check(schema::schema_wire_size(v::inventory_checkpoint_schema,&width),"inventory wire width");
    bool mutated=false;
    while(off+24<=size_t(length)){
        auto *section=data+off;const size_t bytes=size_t(get64(section+16));check(bytes<=size_t(length)-off-24,"valid captured section");
        if(get64(section+8)==sig){
            const uint32_t n=veingine::assets::read_u32_le(section+4);
            for(uint32_t row=0;row<n;++row){
                v::InventoryCheckpointRow native{};auto *wire=section+24+size_t(row)*width;
                check(schema::schema_wire_decode(v::inventory_checkpoint_schema,wire,width,&native),"valid captured inventory row");
                if(native.kind!=v::save_container||native.subject!=hq_id)continue;
                memmove(wire,wire+width,size_t(data+length-wire-width));veingine::assets::write_u32_le(section+4,n-1);put64(section+16,bytes-width);
                const size_t new_length=size_t(length)-width;put64(data+40,new_length);veingine::assets::write_u32_le(data+36,veingine::assets::crc32c(data+48,new_length-48));write_bad(new_length);mutated=true;break;
            }
            break;
        }
        off+=24+bytes;
    }
    check(mutated,"removed actual empty container marker");reject("semantically missing native inventory cannot publish with a valid CRC");free(data);
    check(unlink(path)==0,"remove own test save");
    uint32_t timber{};check(v::content_find_resource(content,"timber",&timber),"authored timber key");
    for(unsigned frame=0;frame<250;++frame){
        check(v::match_tick(a)&&v::match_tick(b)&&a->tick==b->tick,"actual next match ticks");
        const auto pa=get<s::Transform>(*a,actor,a->world.scene.local),pb=get<s::Transform>(*b,rebuilt[0],b->world.scene.local);
        uint64_t sa{},sb{};v::OrderView qa{},qb{};
        check(pa&&pb&&pa->translation.x==pb->translation.x&&pa->translation.z==pb->translation.z&&
              v::orders_view(a->orders,actor,&qa)&&v::orders_view(b->orders,rebuilt[0],&qb)&&qa.active==qb.active&&qa.pending==qb.pending&&qa.last==qb.last&&
              v::inventory_quantity(v::logistics_inventory(a->logistics),hq,timber,&sa)&&
              v::inventory_quantity(v::logistics_inventory(b->logistics),v::world_resolve_identity(b->world,v::world_identity(a->world,hq)),timber,&sb)&&sa==sb,"actual position/FIFO and stock continuation");
        const auto ea=v::environment_sample(a->environment),eb=v::environment_sample(b->environment);
        check(ea&&eb&&ea->phase==eb->phase&&ea->weather_from==eb->weather_from&&ea->weather_to==eb->weather_to,"actual environment clock continuation");
        for(uint32_t p=0;p<2;++p)for(uint32_t cell=0;cell<v::map_cell_count(a->world.map);++cell)
            check(v::fog_at(a->fog,p,cell)==v::fog_at(b->fog,p,cell),"actual visibility/history continuation");
        if(!qa.active&&!qa.pending)break;
    }
    uint64_t actual{};v::OrderView final{};
    check(v::inventory_quantity(v::logistics_inventory(b->logistics),v::world_resolve_identity(b->world,v::world_identity(a->world,hq)),timber,&actual)&&actual==3&&
          v::orders_view(b->orders,rebuilt[0],&final)&&final.last==v::ORDER_COMPLETED,"finite source and queued successor completed once");
    v::match_destroy(a);v::match_destroy(b);
}
static void match_file_active_tasks(const v::Content &content,const v::EconomyContent *economy,const v::EnvironmentConfig *weather,v::MatchConfig config){
    config.world.identity_bytes=1<<20;config.actors.max_bodies=12;
    auto *source=v::match_create(&content,economy,weather,config);check(source,"actual active save match");
    const auto owner=source->players[0].entity,actor=source->initial_entities[0],hq=get<v::Player>(*source,owner,source->world.player)->headquarters;
    const auto dep=v::logistics_deposit_entity(source->logistics,0);
    uint32_t timber{},board{},mill{};
    check(v::content_find_resource(content,"timber",&timber)&&v::content_find_resource(content,"board",&board)&&v::content_find_building(content,"mill",&mill),"authored production keys");
    const auto qty=[&](v::MatchRuntime *m,e::EcsEntity subject,uint32_t resource){uint64_t q{};check(v::inventory_quantity(v::logistics_inventory(m->logistics),subject,resource,&q),"actual stock");return q;};
    check(v::match_issue(source,owner,&actor,1,{v::ORDER_GATHER,dep,hq},false).accepted==1,"actual gather for future costs");
    for(unsigned i=0;i<250&&qty(source,hq,timber)!=3;++i)check(v::match_tick(source),"gather finite stock");
    check(qty(source,hq,timber)==3,"three physical timber delivered");
    e::EcsEntity site{};check(v::match_place_site(source,owner,mill,-3.5f,-1.5f,&site)==v::CONSTRUCTION_OK,"actual construction placement");
    check(v::match_issue(source,owner,&actor,1,{v::ORDER_HAUL,hq,site,{timber,1}},false).accepted==1,"physical construction materials haul");
    for(unsigned i=0;i<250&&qty(source,site,timber)!=1;++i)check(v::match_tick(source),"haul materials");
    check(qty(source,site,timber)==1&&qty(source,hq,timber)==2,"actual materials delivered");
    check(v::match_issue(source,owner,&actor,1,{v::ORDER_CONSTRUCT,{},site},false).accepted==1&&
          v::match_issue(source,owner,&actor,1,{v::ORDER_MOVE,{},{},{},-6.5f,-2.5f},true).accepted==1,"active construction and FIFO");
    v::ConstructionTask job{};
    for(unsigned i=0;i<250;++i){check(v::match_tick(source)&&v::construction_task(source->construction,site,&job),"travel to site");if(job.phase==v::CONSTRUCTION_WORKING)break;}
    check(job.phase==v::CONSTRUCTION_WORKING,"actual construction clock active");
    check(v::match_recipe_start(source,owner,hq,0)==v::LOGISTICS_OK&&v::match_recruitment_start(source,owner,hq,0)==v::RECRUITMENT_OK,"actual concurrent production and training");
    check(v::match_tick(source),"first real work tick");
    v::RecipeTask recipe{};v::RecruitmentTask train{};
    check(v::construction_task(source->construction,site,&job)&&job.elapsed_ns&&v::recruitment_task(source->recruitment,hq,&train)&&train.elapsed_ns&&
          v::logistics_recipe_task(source->logistics,hq,&recipe)&&recipe.elapsed_ns,"all actual work clocks partially elapsed");
    char path[]="/tmp/veinbash-tasks-save-XXXXXX";int fd=mkstemp(path);check(fd>=0&&close(fd)==0&&unlink(path)==0,"private task save");
    constexpr uint64_t fingerprint=UINT64_C(0xb031d);const v::MatchSaveLimits budget{8<<20,8<<20,4096};v::MatchRuntime *loaded=nullptr;
    check(v::match_save_file(*source,path,fingerprint,budget,true)==v::MATCH_SAVE_OK&&
          v::match_load_file(&loaded,path,fingerprint,budget,&content,economy,weather,config)==v::MATCH_SAVE_OK,"actual production/construction/recruitment file");
    auto resolve=[&](e::EcsEntity e){return v::world_resolve_identity(loaded->world,v::world_identity(source->world,e));};
    const auto ls=resolve(site),lh=resolve(hq),la=resolve(actor);
    for(unsigned i=0;i<250;++i){
        check(v::match_tick(source)&&v::match_tick(loaded),"uninterrupted and loaded native ticks");
        v::ConstructionTask sa{},sb{};v::RecruitmentTask ra{},rb{};v::RecipeTask pa{},pb{};v::OrderView qa{},qb{};
        const bool ca=v::construction_task(source->construction,site,&sa),cb=v::construction_task(loaded->construction,ls,&sb);
        check(ca==cb&&(!ca||(sa.phase==sb.phase&&sa.elapsed_ns==sb.elapsed_ns))&&
              v::recruitment_task(source->recruitment,hq,&ra)&&v::recruitment_task(loaded->recruitment,lh,&rb)&&ra.phase==rb.phase&&ra.elapsed_ns==rb.elapsed_ns&&
              v::logistics_recipe_task(source->logistics,hq,&pa)&&v::logistics_recipe_task(loaded->logistics,lh,&pb)&&pa.phase==pb.phase&&pa.elapsed_ns==pb.elapsed_ns&&
              v::orders_view(source->orders,actor,&qa)&&v::orders_view(loaded->orders,la,&qb)&&qa.active==qb.active&&qa.pending==qb.pending&&
              qty(source,hq,timber)==qty(loaded,lh,timber)&&qty(source,hq,board)==qty(loaded,lh,board)&&
              v::actors_stats(source->actors).actors==v::actors_stats(loaded->actors).actors,"all clock/stock/FIFO phases equal");
        if(!qa.active&&!qa.pending&&ra.phase==v::RECRUITMENT_COMPLETE&&pa.phase==v::RECIPE_COMPLETE)break;
    }
    check(get<v::ConstructionState>(*loaded,ls,loaded->world.construction_state)->finished&&qty(loaded,lh,board)==1&&qty(loaded,lh,timber)==0&&
          v::recruitment_task(loaded->recruitment,lh,&train)&&train.spawned.generation&&v::actors_stats(loaded->actors).actors==3,"exact once constructed, produced, trained");
    check(unlink(path)==0,"delete own task save");v::match_destroy(source);v::match_destroy(loaded);
}

constexpr char scale_scenario[]=R"LUA(
local side=benchmark_side or 20
local costs={}
for z=0,side-1 do for x=0,side-1 do
  local c=1
  if benchmark_dense and (math.abs(x-side/2)>12 or math.abs(z-side/2)>12) then
    -- Distributed impassable ridges with wide gaps, alternating weighted terrain.
    if x%24>=8 and x%24<=10 and z%24>=4 and z%24<=11 then c=0
    elseif (math.floor(x/12)+math.floor(z/12))%3==0 then c=2
    elseif (math.floor(x/12)+math.floor(z/12))%3==1 then c=3 end
  end
  costs[z*side+x+1]=c
end end
return {version=3,prefabs={
{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}},
{id='timber',components={identity={name='Timber'},item_mass={unit_mass=2}}},
{id='board',components={identity={name='Board'},item_mass={unit_mass=1}}},
{id='worker',components={inventory_capacity={units=8,mass_kg=30},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=90},motion={speed=2,radius=benchmark_dense and .55 or .2},vision={sight=16},attack={damage=benchmark_damage or 100,reach=2.8,period_ns=100000000,impact_ns=100000000}}},
{id='hall',components={inventory_capacity={units=50,mass_kg=200},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Hall'},mesh={key='hall.mesh'},health={hp=100},footprint={width=1,depth=1},vision={sight=5}}},
{id='mill',components={inventory_capacity={units=50,mass_kg=200},interaction_access={offset_x=-1,offset_z=0,range=1.1},identity={name='Mill'},mesh={key='mill.mesh'},health={hp=100},footprint={width=1,depth=1}}}},
map={columns=side,rows=side,cell_size=1,costs=costs,starts={{id='west',building='hall',x=-5.5,z=-5.5},{id='east',building='hall',x=5.5,z=5.5}}}}
)LUA";
// Opt-in benchmark: scaled synthetic authored fixture, actual complete CPU
// MatchRuntime, no rendering, not shipped scenario capacity or GPU FPS.
static uint64_t bench_ns(){
    timespec stamp{};check(clock_gettime(CLOCK_MONOTONIC,&stamp)==0,"benchmark clock");
    return uint64_t(stamp.tv_sec)*1000000000+uint64_t(stamp.tv_nsec);
}
static void percentiles(uint64_t *samples,size_t count,double *p50,double *p95){
    qsort(samples,count,sizeof(*samples),[](const void *a,const void *b){
        const auto x=*static_cast<const uint64_t *>(a),y=*static_cast<const uint64_t *>(b);return x<y?-1:x>y;});
    *p50=double(samples[(count*50+99)/100-1])/1e6;
    *p95=double(samples[(count*95+99)/100-1])/1e6;
}
static void scale_benchmark(const char *root,uint32_t count,bool dense=false,uint32_t participants=1){
    const uint32_t side=dense?1024:512;
    constexpr uint32_t special=3,samples=20;
    check(count>special&&count<=side*(side/2),"benchmark populations fit disjoint half-map");
    constexpr size_t mib=1024*1024;
    char source[sizeof(scale_scenario)+128]{},error[512]{};
    const int written=snprintf(source,sizeof(source),"local benchmark_side=%u; local benchmark_damage=1; local benchmark_dense=%s; %s",side,dense?"true":"false",scale_scenario);
    const v::ContentLimits budget{1000000,64*mib,64*mib,sizeof(source),dense?100000000:20000000};
    v::Content content{};
    check(written>0&&size_t(written)<sizeof(source)&&v::content_load(&content,source,size_t(written),budget,error,sizeof(error)),"scaled authored scenario",error);
    auto *server=a::asset_server_create({root,3,2,1,1,1024,64*1024,4*mib,4096});a::AssetTypeId et{},wt{};
    check(server&&a::asset_register(server,v::economy_content_asset_loader(&budget),&et)==a::ASSET_OK&&
          a::asset_register(server,v::environment_config_loader(),&wt)==a::ASSET_OK,"scaled asset loaders");
    const auto econ=request(server,et,"match_economy.lua",economy,sizeof(economy)-1),env=request(server,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,econ,et));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,env,wt));
    const v::MatchPlayerDef players[]{{"blue","west",true},{"orange","east",false}};
    auto *spawns=static_cast<v::MatchSpawnDef *>(calloc(count,sizeof(v::MatchSpawnDef)));
    check(spawns,"scaled deployment scratch");
    spawns[0]={"worker",0,-1.5f,-5.5f};spawns[1]={"worker",0,3.5f,3.5f};spawns[2]={"worker",1,dense?5.f:4.5f,3.5f};
    if(dense){
        uint32_t written=special;
        for(uint32_t z=1;z<side/2-16&&written<count;z+=2)for(uint32_t x=1;x+1<side&&written<count;x+=2){
            bool clear=true;
            for(int dz=-1;dz<=1;++dz)for(int dx=-1;dx<=1;++dx)
                clear&=content.terrain.costs[(z+dz)*side+x+dx]!=0;
            if(clear)spawns[written++]={"worker",0,float(x)-side*.5f+.5f,float(z)-side*.5f+.5f};
        }
        check(written==count,"dense deployment capacity");
    }else for(uint32_t i=special;i<count;++i){const auto j=i-special;
        spawns[i]={"worker",0,float(j%side)-side*.5f+.5f,float(j/side)-side*.5f+.5f};}
    // Same job thresholds as the shipped authored config; only participant count varies.
    const veingine::jobs::JobConfig jobs{participants-1,size_t(participants)*4,256,1024,65536};
    const v::MatchConfig config{{{count+16,64,96},64*mib,32*mib},{count,4,dense?64*mib:16*mib,64},{count*2,16,128*mib},jobs,
        4*mib,32*mib,256*mib,8,4,50000000,players,2,spawns,count};
    const uint64_t setup_started=bench_ns();
    auto *m=v::match_create(&content,raw,weather,config,{},error,sizeof(error));
    check(m,"actual expanded match runtime",error);free(spawns);
    const uint32_t actual_workers=veingine::jobs::job_worker_count(&m->jobs);
    const bool parallel=veingine::jobs::job_config_would_parallel(config.jobs,count,config.actors.estimated_move_cost,veingine::jobs::job_auto);
    check(actual_workers==(parallel?participants-1:0),"actual job worker count matches auto policy");
    printf("Match fixture %u live actors (synthetic expanded capacities), dense %u, %u requested participants, %u actual (%u workers + caller), setup %.3f ms\n",count,unsigned(dense),participants,actual_workers+1,actual_workers,(bench_ns()-setup_started)/1e6);
    const auto gather=m->initial_entities[0],attacker=m->initial_entities[1],victim=m->initial_entities[2],owner=m->players[0].entity;
    const auto *player=get<v::Player>(*m,owner,m->world.player);check(player&&player->headquarters.generation,"actual HQ");
    const auto deposit=v::logistics_deposit_entity(m->logistics,0);
    uint32_t timber{};check(v::content_find_resource(content,"timber",&timber),"bench resource");
    auto *stock=v::logistics_inventory(m->logistics);
    uint64_t before{},carried{},stored{};
    check(v::inventory_deposit_remaining(stock,deposit,&before)&&
          v::inventory_quantity(stock,gather,timber,&carried)&&v::inventory_quantity(stock,player->headquarters,timber,&stored),
          "bench initial resource conservation");
    const auto total=before+carried+stored;
    uint64_t idle[samples]{},fog[samples]{},moving[samples]{};
    for(unsigned i=0;i<samples;++i){const auto start=bench_ns();check(v::match_tick(m),"idle full tick");idle[i]=bench_ns()-start;}
    const auto *sample=v::environment_sample(m->environment);check(sample,"actual weather sample");
    for(unsigned i=0;i<samples;++i){const auto start=bench_ns();check(v::fog_update(m->fog,m->world,sample->tone.sight),"unchanged fog update");fog[i]=bench_ns()-start;}
    check(v::match_issue(m,owner,&gather,1,{v::ORDER_GATHER,deposit,player->headquarters},false).accepted==1&&
          v::match_issue(m,owner,&attacker,1,{v::ORDER_ATTACK,{},victim},false).accepted==1,"actual gather and combat orders");
    const auto command_start=bench_ns();
    const auto moved=v::match_issue(m,owner,m->initial_entities+special,count-special,{v::ORDER_MOVE,{},{},{},float(side/2)-10.5f,float(side/2)-10.5f},false);
    check(moved.accepted==count-special,"actual full-group formation");
    const auto command_ns=bench_ns()-command_start;
    uint64_t total_moved=0;uint32_t active_log=0,active_combat=0;
    for(unsigned i=0;i<samples;++i){
        const auto start=bench_ns();check(v::match_tick(m),"moving full tick");moving[i]=bench_ns()-start;
        total_moved+=v::actors_stats(m->actors).moved;
        v::LogisticsTask log{};v::CombatTask attack{};
        active_log+=v::logistics_task(m->logistics,gather,&log)&&log.phase!=v::LOGISTICS_COMPLETE;
        active_combat+=v::combat_task(m->combat,attacker,&attack)&&attack.phase==v::COMBAT_STRIKING;
    }
    const auto *health=get<v::Health>(*m,victim,m->world.health);
    uint64_t remaining{};
    check(v::inventory_deposit_remaining(stock,deposit,&remaining)&&v::inventory_quantity(stock,gather,timber,&carried)&&
          v::inventory_quantity(stock,player->headquarters,timber,&stored)&&remaining+carried+stored==total&&
          v::inventory_integrity(stock),"actual stock conservation");
    check(total_moved>uint64_t(count-special)*samples/2&&active_log&&active_combat&&health&&health->hp<90&&remaining<before,
          "actual movement, extraction and combat progressed");
    Digest motion_hash{};
    for(uint32_t i=0;i<count;++i){
        const auto actor=m->initial_entities[i];
        const auto *pose=get<s::Transform>(*m,actor,m->world.scene.local);
        const auto *move=get<v::MoveOrder>(*m,actor,m->world.movement);
        check(pose&&move,"bench actor pose and move");
        fp(motion_hash,pose->translation.x);fp(motion_hash,pose->translation.z);
        add(motion_hash,move->state);add(motion_hash,move->waypoint);add(motion_hash,move->destination);
        add(motion_hash,move->direct_checked);add(motion_hash,move->route.index);add(motion_hash,move->route.generation);
    }
    Digest fog_hash{};
    for(uint32_t p=0;p<m->player_count;++p){
        const auto *cells=v::fog_cells(m->fog,p);check(cells,"final fog cells");
        add(fog_hash,v::fog_revision(m->fog,p));
        for(uint32_t i=0;i<v::map_cell_count(m->world.map);++i)fog_hash.value=(fog_hash.value^cells[i])*UINT64_C(1099511628211);
    }
    const auto ecs=e::ecs_stats(m->world.ecs);const auto actors=v::actors_stats(m->actors);
    const auto inventory=v::inventory_stats(v::logistics_inventory(m->logistics));rusage usage{};
    check(!getrusage(RUSAGE_SELF,&usage),"peak resident memory");
    const double first_ms=double(moving[0])/1e6;
    double i50{},i95{},f50{},f95{},m50{},m95{};percentiles(idle,samples,&i50,&i95);percentiles(fog,samples,&f50,&f95);percentiles(moving,samples,&m50,&m95);
    printf("Match fixture %u participants %u p50/p95 ms: idle %.3f/%.3f fog-stable %.3f/%.3f active %.3f/%.3f first %.3f max %.3f; group issue %.3f ms, moved %llu, gather ticks %u, combat ticks %u, target hp %.1f\n",
        count,actual_workers+1,i50,i95,f50,f95,m50,m95,first_ms,double(moving[samples-1])/1e6,command_ns/1e6,(unsigned long long)total_moved,active_log,active_combat,health->hp);
    printf("Tracked bytes: ECS %zu actor scratch %zu spatial %zu route %zu terrain %zu stock %zu fog %zu; process peak RSS %ld KiB; fog hash %016llx; movement hash %016llx stock %llu+%llu+%llu=%llu\n",
        ecs.allocated_bytes,actors.scratch_bytes,actors.spatial_bytes,actors.route_bytes,actors.terrain_bytes,inventory.allocated_bytes,v::fog_bytes(m->fog),usage.ru_maxrss,(unsigned long long)fog_hash.value,(unsigned long long)motion_hash.value,
        (unsigned long long)remaining,(unsigned long long)carried,(unsigned long long)stored,(unsigned long long)total);
    v::match_destroy(m);a::asset_server_destroy(server);v::content_destroy(&content);
}
static void shipped_benchmark(const char *root){
    constexpr size_t mib=1024*1024,samples=120;
    const v::ContentLimits budget{4096,16*mib,16*mib,mib,8000000};
    auto *server=a::asset_server_create({root,5,4,2,1,1024,16*mib,32*mib,4096});
    a::AssetTypeId ct{},mt{},et{},wt{};
    check(server&&a::asset_register(server,v::content_asset_loader(&budget),&ct)==a::ASSET_OK&&
          a::asset_register(server,v::match_config_loader(),&mt)==a::ASSET_OK&&
          a::asset_register(server,v::economy_content_asset_loader(&budget),&et)==a::ASSET_OK&&
          a::asset_register(server,v::environment_config_loader(),&wt)==a::ASSET_OK,"shipped asset loaders");
    const auto ch=request(server,ct,"veinbash.lua"),mh=request(server,mt,"match.lua"),
               eh=request(server,et,"economy.lua"),wh=request(server,wt,"environment.lua");
    const auto *content=static_cast<const v::Content *>(a::asset_get(server,ch,ct));
    const auto *config=static_cast<const v::MatchConfig *>(a::asset_get(server,mh,mt));
    const auto *economy=static_cast<const v::EconomyContent *>(a::asset_get(server,eh,et));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,wh,wt));
    char error[512]{};auto *m=v::match_create(content,economy,weather,*config,{},error,sizeof(error));
    check(m,"actual shipped MatchRuntime",error);uint64_t elapsed[samples]{};
    for(size_t i=0;i<samples;++i){const auto start=bench_ns();check(v::match_tick(m),"shipped full tick");elapsed[i]=bench_ns()-start;}
    double p50{},p95{};percentiles(elapsed,samples,&p50,&p95);
    const auto ecs=e::ecs_stats(m->world.ecs);const auto actors=v::actors_stats(m->actors);
    const auto stock=v::inventory_stats(v::logistics_inventory(m->logistics));
    printf("Shipped initial CPU MatchRuntime %u live actors / %u actor cap, %u ECS live / %u ECS cap, %u map cells, step %.3f ms, idle p50/p95 %.3f/%.3f ms\n",
        actors.actors,config->actors.max_actors,ecs.entities,config->world.ecs.max_entities,v::map_cell_count(m->world.map),config->step_ns/1e6,p50,p95);
    printf("Tracked bytes: ECS %zu actor scratch %zu spatial %zu route %zu terrain %zu stock %zu fog %zu\n",
        ecs.allocated_bytes,actors.scratch_bytes,actors.spatial_bytes,actors.route_bytes,actors.terrain_bytes,stock.allocated_bytes,v::fog_bytes(m->fog));
    v::match_destroy(m);a::asset_server_destroy(server);
}
int main(int argc,char **argv){
    if(argc==3&&!strcmp(argv[2],"--shipped-scale")){shipped_benchmark(argv[1]);return 0;}
    if((argc==4||argc==5)&&(!strcmp(argv[2],"--scale")||!strcmp(argv[2],"--dense-scale"))){
        char *end{};const auto count=strtoul(argv[3],&end,10);check(end&&!*end&&count<=UINT32_MAX,"scale argument");
        uint32_t participants=1;
        if(argc==5){const auto n=strtoul(argv[4],&end,10);check(end&&!*end&&n>=1&&n<=4,"benchmark participants 1-4");participants=uint32_t(n);}
        scale_benchmark(argv[1],uint32_t(count),!strcmp(argv[2],"--dense-scale"),participants);return 0;
    }

    proxy_generations();
    check(argc==2,"asset root");char error[512]{};
    auto *server=a::asset_server_create({argv[1],4,4,1,1,1024,64*1024,4*1024*1024,4096});a::AssetTypeId et{},wt{},st{},ct{};
    schema::SchemaFileLimits schema_limits{};schema_limits.max_requirements=8;
    check(server&&a::asset_register(server,schema::schema_file_asset_loader(&schema_limits),&st)==a::ASSET_OK,"custom data schema loader");
    const auto sh=request(server,st,"mod/components.schema",mod_schema,sizeof(mod_schema)-1);
    a::AssetError schema_error{};
    auto *bundle=schema::schema_bundle_pin(server,&sh,1,16,1<<20,&schema_error);
    auto mod_limits=limits;mod_limits.schema_bundle=bundle;
    check(bundle&&schema::schema_bundle_requirement_count(bundle)==2&&a::asset_release(server,sh)==a::ASSET_OK&&
          a::asset_reload_memory(server,sh,mod_schema,sizeof(mod_schema)-1)==a::ASSET_BUSY,"typed immutable mod schema bundle");
    check(a::asset_register(server,v::content_asset_loader(&mod_limits),&ct)==a::ASSET_OK,"mod-enabled typed content loader");
    const auto ch=request(server,ct,"mod/scenario.lua",scenario,sizeof(scenario)-1);
    const auto *loaded=static_cast<const v::Content *>(a::asset_get(server,ch,ct));check(loaded,"actual Lua prefab content asset",error);
    const auto &content=*loaded;
    check(content.schema_bundle==bundle,"Content borrows the exact pinned schema graph");
    // Generic engine supports an explicit trusted native-target policy, but
    // this actual moddable world must fail rather than add native capabilities
    // outside prefab authoring/classification. No candidate world is published.
    char bad_schema[sizeof(mod_schema)];memcpy(bad_schema,mod_schema,sizeof(mod_schema));
    char *edge=strstr(bad_schema,"require\tmod.skill");check(edge,"authored dependency fixture");
    // A native capability name is shorter; retain a valid exact byte source.
    constexpr char old_edge[]="require\tmod.skill",new_edge[]="require\tmotion";
    const size_t tail=strlen(edge+sizeof(old_edge)-1)+1;
    memmove(edge+sizeof(new_edge)-1,edge+sizeof(old_edge)-1,tail);memcpy(edge,new_edge,sizeof(new_edge)-1);
    const auto bad_handle=request(server,st,"mod/native-target.schema",bad_schema,strlen(bad_schema));
    auto *bad_bundle=schema::schema_bundle_pin(server,&bad_handle,1,16,1<<20,&schema_error);check(bad_bundle,"valid file graph with untrusted native target");
    auto bad_limits=limits;bad_limits.schema_bundle=bad_bundle;v::Content bad_content{};
    check(v::content_load(&bad_content,scenario,sizeof(scenario)-1,bad_limits,error,sizeof(error)),"valid prefab data with rejected graph policy",error);
    v::World bad_world{};
    check(!v::world_create(&bad_world,&bad_content,{{128,64,96},1<<20})&&!bad_world.ecs,"untrusted mod native capability require rejected before publication");
    v::content_destroy(&bad_content);schema::schema_bundle_destroy(bad_bundle);check(a::asset_release(server,bad_handle)==a::ASSET_OK,"failed candidate releases graph");

    check(server&&a::asset_register(server,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&a::asset_register(server,v::environment_config_loader(),&wt)==a::ASSET_OK,"CPU asset loaders");
    const auto econ=request(server,et,"match_economy.lua",economy,sizeof(economy)-1),env=request(server,wt,"environment.lua");
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,econ,et));const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,env,wt));
    const v::MatchPlayerDef players[]{{"blue","west",true},{"orange","east",false}};
    const v::MatchSpawnDef spawns[]{{"worker",0,-3.5f,-4.5f},{"worker",1,4.5f,3.5f}};
    const v::MatchConfig config{{{128,64,96},1<<20},{8,4,1<<20,64},{128,16,1<<20},{},1<<20,1<<20,1<<20,8,4,step_ns,players,2,spawns,2};
    portable_commands(content,raw,weather,config);
    match_checkpoint_test(content,raw,weather,config);
    match_file_active_tasks(content,raw,weather,config);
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
              v::match_unequip_slot(m,owner,worker,0)==v::INVENTORY_OWNER&&
              v::match_equip_item_instance(m,owner,worker,v::world_identity(m->world,worker),0)==v::INVENTORY_OWNER&&
              v::match_equip_item_instance(m,blue,worker,v::world_identity(m->world,worker),0)==v::INVENTORY_STALE&&
              v::match_equip_item_instance(m,blue,worker,0,0)==v::INVENTORY_STALE&&digest(*m)==initial_stock,
              "immediate equipment actions reject foreign actor or non-item identity without mutation");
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
    duel_config.actors.max_actors=2;duel_config.actors.max_bodies=3;duel_config.world.identity_bytes=1<<20;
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
    char duel_path[]="/tmp/veinbash-duel-save-XXXXXX";const int duelfd=mkstemp(duel_path);check(duelfd>=0&&close(duelfd)==0&&unlink(duel_path)==0,"private duel save");
    constexpr uint64_t duel_fingerprint=UINT64_C(0xd0e1);const v::MatchSaveLimits duel_budget{8<<20,8<<20,4096};
    v::MatchRuntime *duel_loaded=nullptr;const auto scout_id=v::world_identity(duel->world,scout),attacker_id=v::world_identity(duel->world,attacker);
    check(v::match_save_file(*duel,duel_path,duel_fingerprint,duel_budget,true)==v::MATCH_SAVE_OK&&
          v::match_load_file(&duel_loaded,duel_path,duel_fingerprint,duel_budget,&content,raw,weather,duel_config)==v::MATCH_SAVE_OK,"actual pending lethal duel file");
    check(v::match_tick(duel_loaded)&&v::world_corpse(duel_loaded->world,v::world_resolve_identity(duel_loaded->world,scout_id))&&
          !v::world_alive(duel_loaded->world,v::world_resolve_identity(duel_loaded->world,scout_id)),"loaded actual pending strike kills once");
    check(v::match_save_file(*duel_loaded,duel_path,duel_fingerprint,duel_budget)==v::MATCH_SAVE_OK&&
          v::match_load_file(&duel_loaded,duel_path,duel_fingerprint,duel_budget,&content,raw,weather,duel_config)==v::MATCH_SAVE_OK,"actual retained corpse file");
    const auto saved_body=v::world_resolve_identity(duel_loaded->world,scout_id),saved_attacker=v::world_resolve_identity(duel_loaded->world,attacker_id);
    v::CombatTask no_replay{};check(v::world_corpse(duel_loaded->world,saved_body)&&v::match_tick(duel_loaded)&&
          (!v::combat_task(duel_loaded->combat,saved_attacker,&no_replay)||!no_replay.committed_hits),"corpse retained and no replay after load");
    check(unlink(duel_path)==0,"remove own duel save");v::match_destroy(duel_loaded);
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
    check(a::asset_release(server,ch)==a::ASSET_OK,"content graph released before schema bundle");
    schema::schema_bundle_destroy(bundle);a::asset_server_destroy(server);
    puts("MatchRuntime: CPU-only deterministic authority, explicit deployment, placement rollback preflight, actual gather/drop and observation failure independence PASS");
}
