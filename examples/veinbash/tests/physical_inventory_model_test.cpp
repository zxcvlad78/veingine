#include "client/ui/inventory_model.hpp"
#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/world/world_identity.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;namespace ui=v::client;namespace a=veingine::assets;namespace e=veingine::ecs;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"Physical inventory model line %d: %s\n",__LINE__,#x);return 1;}}while(0)
namespace {
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *path){
    a::AssetHandle h{};a::AssetInfo info{};
    if(a::asset_request(server,type,path,0,&h)!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Physical model asset: %s\n",path);abort();}
    return h;
}
const ui::InventoryRow *row(const ui::InventoryModel &m,ui::InventoryRowKind kind,uint64_t id,uint32_t resource=0){return ui::inventory_model_find(m,{kind,id,resource});}
const ui::InventoryRow &required_row(const ui::InventoryModel &m,ui::InventoryRowKind kind,uint64_t id,uint32_t resource=0){
    const auto *r=row(m,kind,id,resource);if(!r){fprintf(stderr,"Missing actual physical row: kind=%u id=%llu resource=%u\n",unsigned(kind),(unsigned long long)id,resource);abort();}return *r;
}
}
#ifdef VEINBASH_PHYSICAL_UI_GL_FIXTURE
bool physical_inventory_popup_fixture(v::MatchRuntime &,e::EcsEntity,const char *,const char *);
#endif
int main(int argc,char **argv){
#ifdef VEINBASH_PHYSICAL_UI_GL_FIXTURE
    CHECK(argc==4);
#else
    CHECK(argc==2);
#endif
    v::ContentLimits limits{128,1<<20,2<<20,65536,1000000};limits.physical_inventory_profile=true;
    auto *assets=a::asset_server_create({argv[1],8,5,2,1,1024,16<<20,32<<20,4096});a::AssetTypeId ct{},et{},mt{},wt{};
    CHECK(assets&&a::asset_register(assets,v::content_asset_loader(&limits),&ct)==a::ASSET_OK&&
          a::asset_register(assets,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(assets,v::match_config_loader(),&mt)==a::ASSET_OK&&a::asset_register(assets,v::environment_config_loader(),&wt)==a::ASSET_OK);
    const auto ch=request(assets,ct,"scenario.lua"),eh=request(assets,et,"economy.lua"),mh=request(assets,mt,"match.lua"),wh=request(assets,wt,"environment.lua");
    const auto *c=static_cast<const v::Content *>(a::asset_get(assets,ch,ct));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(assets,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(assets,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(assets,wh,wt));CHECK(c&&raw&&cfg&&weather&&cfg->ground_item_reach==2);
    char error[512]{};auto *m=v::match_create(c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);const auto alpha=m->players[0].entity,beta=m->players[1].entity;
    const auto actor=veinbash_test::subject(*m,"strong",0),receiver=veinbash_test::subject(*m,"blind",1),scout=veinbash_test::subject(*m,"scout",1);
    CHECK(actor.generation&&receiver.generation&&scout.generation);
    ui::InventoryModel owner{},foreign{};
    // A real slot-only root must be inspectable without any pooled grid.
    CHECK(ui::inventory_model_refresh(owner,*m,alpha,actor)&&owner.physical&&owner.slot_count==3&&owner.count==3&&owner.carried_count==0&&
          !owner.totals.capacity.units&&!owner.totals.capacity.mass_kg&&!owner.totals.mass_kg&&owner.body_lift_kg==6&&
          !ui::inventory_model_access(*m,beta,actor)&&!ui::inventory_model_refresh(foreign,*m,beta,actor)&&!foreign.count);
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,alpha,m->world.player));CHECK(player);const auto hq=player->headquarters;
    CHECK(veinbash_test::reach_storage(*m,actor,hq));v::ItemInstanceView kit[2]{};uint32_t count{};
    CHECK(v::inventory_read_instances(stock,alpha,hq,kit,2,&count)&&count==2);const auto bag=kit[0].entity,other=kit[1].entity;
    const auto bag_id=v::world_identity(m->world,bag),other_id=v::world_identity(m->world,other);
    CHECK(v::match_equip_item_instance(m,alpha,actor,bag_id,0)==v::INVENTORY_OK&&v::match_equip_item_instance(m,alpha,actor,other_id,2)==v::INVENTORY_OK);
    CHECK(ui::inventory_model_refresh(owner,*m,alpha,actor)&&owner.count==5&&owner.totals.mass_kg==1&&
          required_row(owner,ui::InventoryRowKind::slot,0).identity==bag_id&&required_row(owner,ui::InventoryRowKind::slot,2).identity==other_id&&
          required_row(owner,ui::InventoryRowKind::container_header,bag_id).capacity.units==6&&required_row(owner,ui::InventoryRowKind::container_header,other_id).capacity.units==6&&
          !ui::inventory_model_drag_scope(owner).revision&&ui::inventory_model_execute(owner,*m,{},{ui::InventoryRowKind::slot,0},ui::InventoryAction::unequip)==v::INVENTORY_STALE);
    uint32_t ore{};CHECK(v::content_find_resource(*c,"ore",&ore));const auto mine=v::logistics_deposit_entity(m->logistics,0);
    uint64_t load{};CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000&&load<3;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,bag,ore,&load));
    CHECK(load>=3&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq));
    CHECK(ui::inventory_model_refresh(owner,*m,alpha,actor)&&owner.totals.mass_kg==double(load)+1&&
          required_row(owner,ui::InventoryRowKind::container_stock,bag_id,ore).quantity==load&&
          !row(owner,ui::InventoryRowKind::container_stock,other_id,ore));
    const float x=-2.f,z=-4.5f;const v::InventoryEndpoint first{bag},hand{receiver,1};uint64_t sr{},dr{};e::EcsEntity ground{};v::GroundStackView view{};
    CHECK(v::inventory_read_revision(stock,alpha,bag,&sr)&&v::match_drop_stack(m,alpha,actor,first,{ore,2},sr,x,z,&ground)==v::INVENTORY_OK&&v::inventory_ground_stack_view(stock,ground,&view));
    const auto ground_id=v::world_identity(m->world,ground);CHECK(ground_id);
    CHECK(ui::inventory_model_refresh(owner,*m,alpha,actor)&&owner.carried_count==1&&
          required_row(owner,ui::InventoryRowKind::ground_stack,ground_id).quantity==2&&required_row(owner,ui::InventoryRowKind::container_stock,bag_id,ore).quantity==load-2);
#ifdef VEINBASH_PHYSICAL_UI_GL_FIXTURE
    CHECK(physical_inventory_popup_fixture(*m,actor,argv[2],argv[3]));
#endif
    // Native 3D reach is independent of idle command readiness. Hidden foreign
    // observation, invalid owner and out-of-range points are not published.
    CHECK(v::match_ground_observable(*m,alpha,actor,x,view.y,z)&&!v::match_ground_observable(*m,beta,actor,x,view.y,z)&&
          !v::match_ground_observable(*m,alpha,actor,x,view.y+cfg->ground_item_reach+1,z)&&
          !v::match_visible(*m,beta,x,z)&&ui::inventory_model_refresh(foreign,*m,beta,receiver)&&!foreign.carried_count);
    // Actual movement keeps visible-in-reach observation available even while
    // command readiness is false; leaving reach hides the still-visible item.
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_MOVE,{},{},{},-7.5f,-4.5f})&&!v::match_can_change_equipment(*m,alpha,actor)&&
          ui::inventory_model_refresh(owner,*m,alpha,actor)&&owner.carried_count==1);
    for(uint32_t t=0;t<2000&&v::match_ground_observable(*m,alpha,actor,x,view.y,z);++t)CHECK(v::match_tick(m));
    CHECK(v::match_visible(*m,alpha,x,z)&&!v::match_ground_observable(*m,alpha,actor,x,view.y,z)&&
          ui::inventory_model_refresh(owner,*m,alpha,actor)&&!owner.carried_count&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&
          veinbash_test::reach_storage(*m,actor,hq)&&ui::inventory_model_refresh(owner,*m,alpha,actor)&&owner.carried_count==1);
    CHECK(veinbash_test::order(*m,scout,{v::ORDER_MOVE,{},{},{},-.5f,-5.5f}));
    for(uint32_t t=0;t<2000&&!v::match_visible(*m,beta,x,z);++t)CHECK(v::match_tick(m));
    CHECK(v::match_visible(*m,beta,x,z)&&ui::inventory_model_refresh(foreign,*m,beta,receiver)&&foreign.carried_count==1&&
          required_row(foreign,ui::InventoryRowKind::ground_stack,ground_id).quantity==2&&v::inventory_read_revision(stock,beta,receiver,&dr));
    const auto prior=view.revision;CHECK(v::match_pickup_stack(m,beta,receiver,ground_id,hand,1,prior,dr)==v::INVENTORY_OK&&v::inventory_ground_stack_view(stock,ground,&view));
    CHECK(ui::inventory_model_refresh(owner,*m,alpha,actor)&&ui::inventory_model_refresh(foreign,*m,beta,receiver)&&
          required_row(owner,ui::InventoryRowKind::ground_stack,ground_id).quantity==1&&required_row(owner,ui::InventoryRowKind::ground_stack,ground_id).native_revision!=prior&&
          required_row(foreign,ui::InventoryRowKind::slot,1).quantity==1&&required_row(foreign,ui::InventoryRowKind::slot,1).resource==ore&&foreign.totals.mass_kg==1);
    CHECK(v::inventory_read_revision(stock,beta,receiver,&dr)&&v::match_pickup_stack(m,beta,receiver,ground_id,hand,1,view.revision,dr)==v::INVENTORY_OK&&
          !e::ecs_alive(m->world.ecs,ground)&&ui::inventory_model_refresh(owner,*m,alpha,actor)&&ui::inventory_model_refresh(foreign,*m,beta,receiver)&&
          !owner.carried_count&&!foreign.carried_count&&!row(owner,ui::InventoryRowKind::ground_stack,ground_id)&&required_row(foreign,ui::InventoryRowKind::slot,1).quantity==2);
#ifdef VEINBASH_PHYSICAL_UI_GL_FIXTURE
    char grip_capture[1024]{};const int path_n=snprintf(grip_capture,sizeof(grip_capture),"%s-grip.bmp",argv[3]);
    CHECK(path_n>0&&size_t(path_n)<sizeof(grip_capture)&&physical_inventory_popup_fixture(*m,receiver,argv[2],grip_capture));
#endif
    // Drop a real nonempty bag: only ownerless object and total physical mass,
    // never expose the actual bag contents as vicinity rows.
    CHECK(v::inventory_read_revision(stock,alpha,actor,&sr)&&v::match_drop_item_instance(m,alpha,actor,bag_id,0,sr,x,z)==v::INVENTORY_OK);
    v::GroundItemView gv{};CHECK(v::inventory_ground_view(stock,bag,&gv)&&ui::inventory_model_refresh(owner,*m,alpha,actor)&&ui::inventory_model_refresh(foreign,*m,beta,receiver));
    CHECK(owner.carried_count==1&&required_row(owner,ui::InventoryRowKind::ground_item,bag_id).mass_kg==gv.mass_kg&&
          required_row(foreign,ui::InventoryRowKind::ground_item,bag_id).quantity==1&&!row(owner,ui::InventoryRowKind::container_header,bag_id)&&
          !row(owner,ui::InventoryRowKind::container_stock,bag_id,ore)&&!row(foreign,ui::InventoryRowKind::container_stock,bag_id,ore)&&
          row(owner,ui::InventoryRowKind::container_header,other_id)&&required_row(owner,ui::InventoryRowKind::slot,0).resource==v::inventory_no_item);
    CHECK(v::inventory_read_revision(stock,alpha,actor,&dr)&&v::match_pickup_item_instance(m,alpha,actor,bag_id,0,gv.revision,dr)==v::INVENTORY_OK&&
          e::ecs_alive(m->world.ecs,bag)&&ui::inventory_model_refresh(owner,*m,alpha,actor)&&ui::inventory_model_refresh(foreign,*m,beta,receiver)&&
          !owner.carried_count&&!foreign.carried_count&&required_row(owner,ui::InventoryRowKind::container_stock,bag_id,ore).quantity==load-2&&v::inventory_integrity(stock));
    ui::inventory_model_destroy(owner);ui::inventory_model_destroy(foreign);v::match_destroy(m);a::asset_server_destroy(assets);
    puts("Physical read-only inventory model: actual body slots, two exact bags, load, grip quantities, 3D reach/fog, partial/retired ground, no private ground contents PASS");return 0;
}
