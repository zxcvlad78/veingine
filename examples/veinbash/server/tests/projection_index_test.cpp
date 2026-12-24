#include "assets.hpp"
#include "projection.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/map_seed.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace l=veingine::loop;
namespace scene=veingine::scene;namespace ecs=veingine::ecs;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Projection index: %s\n",label);exit(1);}}
uint64_t clock(){uint64_t now{};require(l::loop_monotonic_now(nullptr,&now),"clock");return now;}
struct Fixture {s::MatchSession session; s::ProjectionWriter *direct,*batch; s::Projection view;uint64_t ordinal;};
void open(Fixture &f,const char *root,const char *map){
    s::Options o{};o.root=root;o.catalog="session_catalog.lua";o.map=map;volatile sig_atomic_t stopping{};
    require(s::session_open(&f.session,o,&stopping),"authored native match");
    f.direct=s::projection_writer_create(f.session.match);f.batch=s::projection_writer_create(f.session.match);
    require(f.direct&&f.batch&&s::projection_init(&f.view,f.session.authority_fingerprint),"projection writers");
}
void close(Fixture &f){s::projection_destroy(&f.view);s::projection_writer_destroy(f.direct);s::projection_writer_destroy(f.batch);s::session_close(&f.session);}
// Raw byte equality includes all canonical ECSDB sections, fog, environment,
// stable row ordering and private stock. Reinitialize decoder when owner changes.
uint32_t native_equipment_count(const v::MatchRuntime &m,ecs::EcsEntity entity){
    const auto *stock=v::logistics_inventory(m.logistics);const v::InventoryEquipmentSlot *layout{};uint32_t slots{},count=0;
    if(v::inventory_equipment_layout(stock,entity,&layout,&slots))for(uint32_t slot=0;slot<slots;++slot){uint32_t item{};require(v::inventory_slot_resource(stock,entity,slot,&item),"native slot read");count+=item!=v::inventory_no_item;}
    return count;
}
size_t compare(Fixture &f,uint32_t player,bool fits=true){
    auto &m=*f.session.match;const auto owner=m.players[player].entity;const uint8_t *a{},*b{};size_t na{},nb{};const auto sig=f.session.authority_fingerprint;
    const bool direct=s::projection_encode(f.direct,m,owner,sig,&a,&na),batch=s::projection_encode_batch(f.batch,m,owner,sig,&b,&nb);
    require(direct==fits&&batch==fits,"matching bounded outcomes");
    if(!fits){require(!a&&!b&&!na&&!nb,"never publish partial overflow");return 0;}
    require(a&&b&&na==nb&&!memcmp(a,b,na),"byte-identical fresh and cached projection");
    s::projection_destroy(&f.view);require(s::projection_init(&f.view,sig)&&s::projection_apply(&f.view,b,nb,m.tick,++f.ordinal,0),"actual candidate decode");
    for(uint32_t i=0;i<f.view.count;++i){const auto &row=f.view.current[i];const auto entity=v::world_resolve_identity(m.world,row.id);
        require(entity.generation&&v::world_alive(m.world,entity)&&row.owned==(v::world_owner(m.world,entity)==owner),"native owner and alive gate");
        require(row.owned||v::fog_at(m.fog,player,row.render.visibility_cell)==v::FOG_VISIBLE,"foreign exact authoritative fog");
        require(row.owned||!row.has_stock,"no foreign stock");
        if(row.movable){v::ActorView actual{};require(v::world_actor_view(m.world,entity,&actual)&&row.appearance_code==actual.appearance_code,"actual native appearance");
            const auto *stock=v::logistics_inventory(m.logistics);const v::InventoryEquipmentSlot *layout{};uint32_t slots{};
            if(v::inventory_equipment_layout(stock,entity,&layout,&slots))for(uint32_t slot=0;slot<slots;++slot){uint32_t item{},display{};
                require(v::inventory_slot_resource(stock,entity,slot,&item)&&s::projection_equipped_resource(f.view,row,slot,&display)&&item==display,"actual native equipped resources");}
            require(row.equipment_count==native_equipment_count(m,entity),"no invented attachment rows");
        }}
    for(uint32_t i=0;i<f.view.equipment.count;++i)require(s::projection_find(f.view,f.view.equipment.rows[i].actor),"no equip row for hidden/dead actor");
    for(uint32_t i=0;i<f.view.deposit_count;++i)require(v::fog_at(m.fog,player,f.view.deposits[i].render.access_cell)==v::FOG_VISIBLE,"deposit exact authoritative fog");
    return nb;
}
void stale_rejected(Fixture &f,uint32_t player){const auto &m=*f.session.match;const uint8_t *wire{};size_t bytes{};
    require(!s::projection_encode_batch(f.batch,m,m.players[player].entity,f.session.authority_fingerprint,&wire,&bytes)&&!wire&&!bytes,"stale selected native row fails closed before publish");}
void all(Fixture &f){for(uint32_t i=0;i<f.session.match->player_count;++i)compare(f,i);}
void regression(const char *assets){Fixture f{};open(f,assets,"reach_of_the_fallen");auto &m=*f.session.match;require(m.player_count>=2,"two authored players");
    all(f);require(s::projection_writer_index_stats(f.batch).builds==1&&!s::projection_writer_index_stats(f.direct).allocated_bytes,"one shared index, fresh writer no allocation");
    const auto owner=m.players[0].entity;compare(f,0);require(f.view.equipment.count>0,"actual equipped own actors");const auto before=s::projection_writer_index_stats(f.batch);require(before.builds==1&&before.allocated_bytes,"reuse same epoch");
    // Authoritative placement creates an entity without incrementing match.tick.
    const auto tick=m.tick;const auto &start=*m.players[0].start;ecs::EcsEntity home{};
    s::projection_writer_invalidate(f.batch);require(v::match_place_headquarters(&m,owner,start.x,start.z,&home)==v::PLACEMENT_OK&&m.tick==tick,"same-tick native HQ placement");
    compare(f,0);const auto id=v::world_identity(m.world,home);require(s::projection_find(f.view,id)&&s::projection_find(f.view,id)->has_stock,"new own HQ after same-tick invalidation");all(f);
    require(s::projection_writer_index_stats(f.batch).builds==2,"one rebuild after mutation");
    // Map cost revision independently invalidates membership if a caller
    // forgot explicit invalidation. The actual transport still invalidates first.
    uint32_t cell=0;uint16_t cost{};
    while(cell<v::map_cell_count(m.world.map)&&(!v::map_base_cost(m.world.map,cell,&cost)||!cost))++cell;
    const auto revision=v::map_revision(m.world.map);
    require(cell<v::map_cell_count(m.world.map)&&v::map_set_cost(m.world.map,cell,0)&&v::map_revision(m.world.map)!=revision&&m.tick==tick,"same-tick native map revision");
    all(f);require(s::projection_writer_index_stats(f.batch).builds==3,"map revision independently rebuilds");
    require(v::map_set_cost(m.world.map,cell,cost),"restore authored map cost");
    // Native ECS test edits model an actor crossing fog cells and death/owner
    // changes within one transport epoch. Restore original state before tick.
    ecs::EcsEntity local{},foreign{};for(uint32_t i=0;i<m.initial_count;++i){const auto e=m.initial_entities[i];const auto *p=static_cast<const scene::Transform *>(ecs::ecs_get_const(m.world.ecs,e,m.world.scene.local));if(!p)continue;
        if(v::world_owner(m.world,e)==owner)local=e;else if(!v::match_visible(m,owner,p->translation.x,p->translation.z)&&native_equipment_count(m,e))foreign=e;}
    require(local.generation&&foreign.generation,"native hidden equipped foreign and owned actors");
    auto *pose=static_cast<scene::Transform *>(ecs::ecs_get(m.world.ecs,foreign,m.world.scene.local));const auto original=*pose;
    const auto *own_pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(m.world.ecs,local,m.world.scene.local));const auto foreign_id=v::world_identity(m.world,foreign);
    compare(f,0);require(!s::projection_find(f.view,foreign_id),"hidden actor not published");
    s::projection_writer_invalidate(f.batch);pose->translation=own_pose->translation;require(v::fog_update(m.fog,m.world),"native fog refresh");
    compare(f,0);const auto *visible=s::projection_find(f.view,foreign_id);require(visible&&!visible->owned&&visible->equipment_count,"entered authoritative visible cell with actual native equipment");all(f);
    // Defense in depth: even an accidentally stale selected row cannot disclose
    // a now-hidden transform. The caller still must invalidate before publishing.
    *pose=original;require(v::fog_update(m.fog,m.world),"test stale hidden movement");stale_rejected(f,0);
    s::projection_writer_invalidate(f.batch);pose->translation=own_pose->translation;require(v::fog_update(m.fog,m.world),"return visible for death test");compare(f,0);
    auto *health=static_cast<v::Health *>(ecs::ecs_get(m.world.ecs,foreign,m.world.health));require(health,"actor health");const auto hp=*health;
    health->hp=0;stale_rejected(f,0);s::projection_writer_invalidate(f.batch);compare(f,0);require(!s::projection_find(f.view,foreign_id),"dead actor removed");
    s::projection_writer_invalidate(f.batch);*health=hp;auto *native_owner=static_cast<v::Owner *>(ecs::ecs_get(m.world.ecs,foreign,m.world.owner));const auto prior=*native_owner;native_owner->owner=owner;
    compare(f,0);require(s::projection_find(f.view,foreign_id)&&s::projection_find(f.view,foreign_id)->owned,"new actual owner chain");
    *native_owner=prior;stale_rejected(f,0);s::projection_writer_invalidate(f.batch);*pose=original;require(v::fog_update(m.fog,m.world),"restore native visibility");compare(f,0);require(!s::projection_find(f.view,foreign_id),"left visible cell");
    const auto last=s::projection_writer_index_stats(f.batch).builds;require(v::match_tick(&m)&&m.tick>tick,"native next tick");all(f);require(s::projection_writer_index_stats(f.batch).builds==last+1,"tick automatically invalidates cached membership");
    printf("Projection index: exact bytes/owner/fog/stock/deposits/appearance/equipment, same-tick placement/death/ownership and movement, tick rebuild PASS\n");close(f);
}
void metrics(const char *name,uint64_t *samples,size_t count){qsort(samples,count,sizeof(*samples),[](const void *a,const void *b){const auto x=*static_cast<const uint64_t *>(a),y=*static_cast<const uint64_t *>(b);return x<y?-1:x>y?1:0;});printf(" %s_us_min=%.3f %s_us_p50=%.3f %s_us_max=%.3f",name,samples[0]/1000.,name,samples[count/2]/1000.,name,samples[count-1]/1000.);}
void probe(const char *root,uint32_t expected,bool multi){Fixture f{};open(f,root,"multiseat_fixture");auto &m=*f.session.match;const uint32_t pulls=multi?m.player_count:1;const bool fits=multi||expected<=s::projection_limit;
    size_t wire_bytes=0,equipment_rows=0;for(uint32_t p=0;p<pulls;++p){wire_bytes+=compare(f,p,fits);equipment_rows+=f.view.equipment.count;if(!multi&&fits)require(f.view.count==expected,"authored visible count");}
    if(multi&&m.initial_count>m.player_count)require(equipment_rows>=m.initial_count,"dense fixture includes real equipped owned actor rows");
    const auto sig=f.session.authority_fingerprint;constexpr size_t reps=31;uint64_t direct[reps]{},first[reps]{},cached[reps]{};
    for(size_t i=0;i<reps;++i){const uint8_t *wire{};size_t bytes{};auto a=clock();for(uint32_t p=0;p<pulls;++p)require(s::projection_encode(f.direct,m,m.players[p].entity,sig,&wire,&bytes)==fits,"direct encode");auto b=clock();
        s::projection_writer_invalidate(f.batch);const auto c=clock();for(uint32_t p=0;p<pulls;++p)require(s::projection_encode_batch(f.batch,m,m.players[p].entity,sig,&wire,&bytes)==fits,"first batch encode");const auto d=clock();
        for(uint32_t p=0;p<pulls;++p)require(s::projection_encode_batch(f.batch,m,m.players[p].entity,sig,&wire,&bytes)==fits,"cached encode");
        const auto e=clock();direct[i]=b-a;first[i]=d-c;cached[i]=e-d;}
    const auto stats=s::projection_writer_index_stats(f.batch);require(stats.builds==reps+1,"exact one build per explicit epoch");
    printf("INDEX_PROBE initial_actors=%u seats=%u pulls=%u fits=%d wire_bytes=%zu equipment_rows=%zu rows=%u occupied=%u index_bytes=%zu builds=%llu",m.initial_count,m.player_count,pulls,fits,wire_bytes,equipment_rows,stats.rows,stats.occupied_cells,stats.allocated_bytes,(unsigned long long)stats.builds);
    metrics("fresh",direct,reps);metrics("batch_first_includes_index",first,reps);metrics("batch_reused",cached,reps);puts("");close(f);
}
}
int main(int argc,char **argv){if(argc==2){regression(argv[1]);return 0;}require(argc==3,"assets [visible rows or multi]");uint32_t expected{};const bool multi=!strcmp(argv[2],"multi");require(multi||v::parse_map_seed(argv[2],&expected),"expected fixture rows");probe(argv[1],expected,multi);}
