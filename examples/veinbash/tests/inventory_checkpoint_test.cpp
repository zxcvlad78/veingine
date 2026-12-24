#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::examples::veinbash;
namespace e=veingine::ecs;namespace db=veingine::ecsdb;namespace sc=veingine::schema;
static void check(bool ok,const char *label){if(!ok){fprintf(stderr,"Inventory checkpoint: %s\n",label);exit(1);}}
static e::EcsEntity addressed(World &w,const PrefabDefinition *prefab=nullptr){
    e::EcsEntity out{};check(world_identity_prepare(w,1),"identity reserve");
    const auto rc=prefab?world_spawn_prefab(w,*prefab,{nullptr,0},1,&out):
        e::ecs_spawn(w.ecs,{&w.network_identity,1},&out);
    check(rc==e::ECS_OK&&world_identity_publish(w,&out,1),"addressed entity");return out;
}
static uint64_t qty(InventoryLedger *l,e::EcsEntity c,uint32_t r){uint64_t n{};check(inventory_quantity(l,c,r,&n),"quantity");return n;}
static uint64_t deposit(InventoryLedger *l,e::EcsEntity c){uint64_t n{};check(inventory_deposit_remaining(l,c,&n),"deposit");return n;}
static uint64_t signature(InventoryLedger *l,const World &w){
    InventoryCheckpointRow rows[32]{};uint32_t count{};size_t bytes{};
    check(inventory_checkpoint_collect(l,w,rows,32,&count)&&sc::schema_wire_size(inventory_checkpoint_schema,&bytes),"capture digest");
    auto *wire=static_cast<uint8_t *>(malloc(bytes));check(wire,"wire scratch");
    uint64_t h=UINT64_C(14695981039346656037);
    for(uint32_t i=0;i<count;++i){
        check(sc::schema_wire_encode(inventory_checkpoint_schema,rows+i,wire,bytes),"wire digest");
        for(size_t j=0;j<bytes;++j)h=(h^wire[j])*UINT64_C(1099511628211);
    }
    free(wire);return h;
}
int main(){
    constexpr char source[]=R"LUA(return {version=3,prefabs={
      {id='ore',components={item_mass={unit_mass=1}}},
      {id='relic',components={item_mass={unit_mass=2},instance_item={},durability={current=100,maximum=100}}},
      {id='tool',components={item_mass={unit_mass=1}}},
      {id='worker',components={motion={speed=1,radius=.2},inventory_capacity={units=20,mass_kg=30}}},
      {id='hall',components={footprint={width=1,depth=1}}}},
      map={columns=4,rows=4,cell_size=2,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},starts={{id='a',building='hall',x=-3,z=-3}}}})LUA";
    Content c{};char error[128]{};
    check(content_load(&c,source,sizeof(source)-1,{64,65536,1<<20,65536,100000},error,sizeof(error)),error);
    World a{},b{};const WorldConfig cfg{{48,64,96},1<<20,1<<20};
    check(world_create(&a,&c,cfg)&&world_create(&b,&c,cfg),"actual worlds");
    const InventoryConfig inv{16,8,1<<20,4,4};
    auto *old=inventory_create(a.ecs,&c,inv,a.owner,a.inventory_capacity,&a);
    auto *next=inventory_create(b.ecs,&c,inv,b.owner,b.inventory_capacity,&b);check(old&&next,"actual ledgers");
    uint32_t ore{},relic{},tool{},worker{};
    check(content_find_resource(c,"ore",&ore)&&content_find_resource(c,"relic",&relic)&&
          content_find_resource(c,"tool",&tool)&&content_find_actor(c,"worker",&worker),"authored keys");
    const uint32_t allowed[]{relic,tool};
    const InventoryEquipmentSlot slots[]{{"left",allowed,2},{"middle",allowed,2},{"right",allowed,2,relic}};
    e::EcsEntity owner{},target_owner{};
    check(world_add_player(&a,0,&owner)==e::ECS_OK&&world_add_player(&b,0,&target_owner)==e::ECS_OK,"actual owner");
    const auto actor=addressed(a,c.actors[worker]),warehouse=addressed(a),empty=addressed(a),mine=addressed(a);
    // Different local allocation/publication order, same authored composition.
    const auto mine2=addressed(b),empty2=addressed(b),wh2=addressed(b),actor2=addressed(b,c.actors[worker]);
    check(actor!=actor2&&warehouse!=wh2,"local handles differ");
    auto bootstrap=[&](InventoryLedger *l,e::EcsEntity o,e::EcsEntity act,e::EcsEntity wh,e::EcsEntity em,e::EcsEntity d){
        return inventory_attach(l,act,o,{20,30},slots,3)==INVENTORY_OK&&inventory_attach(l,wh,o,{20,30},slots,3)==INVENTORY_OK&&
            inventory_attach(l,em,o,{5,5})==INVENTORY_OK&&inventory_add_deposit(l,d,ore,10,tool)==INVENTORY_OK;
    };
    check(bootstrap(old,owner,actor,warehouse,empty,mine)&&bootstrap(next,target_owner,actor2,wh2,empty2,mine2),"authored empty layout/deposits");
    e::EcsEntity x{},y{};
    check(inventory_seed(old,owner,actor,{ore,2})==INVENTORY_OK&&inventory_seed(old,owner,actor,{tool,2})==INVENTORY_OK&&
          inventory_seed(old,owner,warehouse,{ore,4})==INVENTORY_OK&&
          inventory_seed_slots(old,owner,actor)==INVENTORY_OK&&inventory_slot_instance(old,actor,2,&x)&&x.generation&&inventory_seed_instance(old,owner,warehouse,relic,&y)==INVENTORY_OK&&
          inventory_damage_instance(old,owner,x,11)==INVENTORY_OK&&inventory_damage_instance(old,owner,y,33)==INVENTORY_OK&&
          inventory_equip_slot(old,owner,actor,0,tool)==INVENTORY_OK&&inventory_equip_slot(old,owner,actor,1,tool)==INVENTORY_OK&&inventory_equip_instance(old,owner,x,2)==INVENTORY_OK,
          "actual mixed commodity, reservation, unique item durability");
    inventory_finish_bootstrap(old);
    check(inventory_extract(old,owner,actor,mine,2)==INVENTORY_OK&&inventory_integrity(old),"real extraction before save");
    // Unique ECS payload restored by ordinary component codec, not duplicated
    // inside location rows. Candidate already has exact unique entities.
    const auto y2=addressed(b,c.resources[relic]),x2=addressed(b,c.resources[relic]);
    const e::EcsEntity src_items[]{x,y},dst_items[]{x2,y2};
    size_t durability_size{};check(sc::schema_wire_size(durability_schema,&durability_size),"durability schema");
    auto *durability_wire=static_cast<uint8_t *>(malloc(durability_size));check(durability_wire,"durability scratch");
    for(uint32_t i=0;i<2;++i){
        const auto *from=e::ecs_get_const(a.ecs,src_items[i],a.durability);
        Durability value{};
        check(from&&sc::schema_wire_encode(durability_schema,from,durability_wire,durability_size)&&
              sc::schema_wire_decode(durability_schema,durability_wire,durability_size,&value)&&
              e::ecs_set(b.ecs,dst_items[i],b.durability,&value)==e::ECS_OK,"native durability restored once");
    }
    free(durability_wire);
    db::SnapshotEntity captured[16]{},mapping[16]{};uint32_t id_count{};uint64_t issued{};
    check(world_identity_collect(a,captured,16,&id_count,&issued)&&id_count==7,"source identities");
    for(uint32_t i=0;i<id_count;++i){
        const auto r=captured[i];
        const e::EcsEntity resolved=r.entity==owner?target_owner:r.entity==actor?actor2:r.entity==warehouse?wh2:
            r.entity==empty?empty2:r.entity==mine?mine2:r.entity==x?x2:r.entity==y?y2:e::EcsEntity{};
        check(resolved.generation,"candidate row remap");mapping[i]={r.id,resolved};
    }
    uint64_t scratch[1]{};check(world_identity_restore(b,mapping,id_count,issued,scratch,1),"restore stable identities");
    InventoryCheckpointRow rows[32]{},decoded[32]{};uint32_t count=99;size_t wire_size{};
    check(!inventory_checkpoint_collect(old,a,rows,1,&count)&&count==0,"bounded capture fails with no count");
    check(sc::schema_valid(inventory_checkpoint_schema)&&sc::schema_wire_size(inventory_checkpoint_schema,&wire_size)&&
          inventory_checkpoint_collect(old,a,rows,32,&count)&&count==11,"canonical row count incl empty container");
    auto *wire=static_cast<uint8_t *>(malloc(wire_size));check(wire,"row wire");
    uint32_t actor_stack=UINT32_MAX,reservation=UINT32_MAX,first_item=UINT32_MAX,second_item=UINT32_MAX,deposit_row=UINT32_MAX;
    for(uint32_t i=0;i<count;++i){
        check(sc::schema_wire_encode(inventory_checkpoint_schema,rows+i,wire,wire_size)&&
              sc::schema_wire_decode(inventory_checkpoint_schema,wire,wire_size,decoded+i),"shared portable wire");
        if(rows[i].kind==save_stack&&rows[i].subject==world_identity(a,actor)&&!strcmp(rows[i].resource,"tool"))actor_stack=i;
        if(rows[i].kind==save_reservation)reservation=i;
        if(rows[i].kind==save_instance&&rows[i].item==world_identity(a,x))first_item=i;
        if(rows[i].kind==save_instance&&rows[i].item==world_identity(a,y))second_item=i;
        if(rows[i].kind==save_deposit)deposit_row=i;
        if(rows[i].kind==save_stack)check(strcmp(rows[i].resource,"relic"),"commodity rows exclude aggregate unique count");
    }
    free(wire);
    check(actor_stack!=UINT32_MAX&&reservation!=UINT32_MAX&&first_item!=UINT32_MAX&&second_item!=UINT32_MAX&&deposit_row!=UINT32_MAX,"locate native rows");
    auto unchanged=[&]{
        uint32_t slot{};ItemInstanceView view{};
        check(qty(next,actor2,ore)==0&&qty(next,actor2,tool)==0&&qty(next,wh2,ore)==0&&
              deposit(next,mine2)==10&&inventory_slot_resource(next,actor2,0,&slot)&&slot==inventory_no_item&&
              !inventory_instance_view(next,x2,&view)&&!inventory_instance_view(next,y2,&view)&&inventory_integrity(next),
              "malformed checkpoint leaves candidate ledger unchanged");
    };
    constexpr size_t budget=1<<20;
    auto bad=[&]{check(!inventory_checkpoint_restore(next,b,decoded,count,budget),"malformed row rejected");unchanged();};
    check(!inventory_checkpoint_restore(next,b,decoded,count,0),"scratch budget");unchanged();
    check(!inventory_checkpoint_restore(next,b,decoded,count-1,budget),"incomplete coverage");unchanged();
    auto save=decoded[actor_stack];decoded[actor_stack].quantity=UINT64_MAX;bad();decoded[actor_stack]=save;
    decoded[actor_stack].quantity=1;bad();decoded[actor_stack]=save;
    strcpy(decoded[actor_stack].resource,"missing");bad();decoded[actor_stack]=save;
    strcpy(decoded[actor_stack].resource,"relic");bad();decoded[actor_stack]=save;
    save=decoded[reservation];strcpy(decoded[reservation].slot,"ghost");bad();decoded[reservation]=save;
    save=decoded[first_item];strcpy(decoded[first_item].slot,"left");bad();decoded[first_item]=save;
    save=decoded[second_item];decoded[second_item].item=decoded[first_item].item;bad();decoded[second_item]=save;
    save=decoded[deposit_row];decoded[deposit_row].quantity=11;bad();decoded[deposit_row]=save;
    strcpy(decoded[deposit_row].required_tool,"relic");bad();decoded[deposit_row]=save;
    // Duplicate and missing row taken as a complete candidate failure.
    save=decoded[1];decoded[1]=decoded[0];bad();decoded[1]=save;
    check(inventory_checkpoint_restore(next,b,decoded,count,budget),"restore unpublished candidate inventory");
    check(signature(old,a)==signature(next,b)&&inventory_integrity(next)&&deposit(next,mine2)==8&&
          qty(next,actor2,ore)==4&&qty(next,actor2,tool)==2&&qty(next,actor2,relic)==1&&qty(next,wh2,relic)==1&&qty(next,empty2,ore)==0,
          "exact cross-world canonical inventory roundtrip with no unique double count");
    ItemInstanceView vx{},vy{};
    check(inventory_instance_view(next,x2,&vx)&&vx.container==actor2&&vx.slot==2&&vx.durability==89&&
          inventory_instance_view(next,y2,&vy)&&vy.container==wh2&&vy.slot==inventory_no_item&&vy.durability==67&&
          world_identity(b,x2)==world_identity(a,x)&&world_identity(b,y2)==world_identity(a,y),"same stable unique identity and native durability");
    check(inventory_seed(next,target_owner,actor2,{ore,1})==INVENTORY_SEALED&&
          inventory_extract(next,target_owner,actor2,mine2,1)==INVENTORY_OK&&
          inventory_extract(old,owner,actor,mine,1)==INVENTORY_OK&&signature(old,a)==signature(next,b)&&
          inventory_transfer(next,target_owner,actor2,wh2,{tool,2})==INVENTORY_TOOL&&inventory_integrity(next),
          "continued native extraction/conservation and preserved reservation, bootstrap sealed");
    inventory_destroy(next);inventory_destroy(old);world_destroy(&b);world_destroy(&a);content_destroy(&c);
    puts("Inventory checkpoint: portable private stocks, exact existing unique locations/durability, authored keys, deposits, capacity and reservation roundtrip PASS");
}
