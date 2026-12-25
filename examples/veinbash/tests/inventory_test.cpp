#include "content/content.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "simulation/world/world.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::examples::veinbash;
namespace ecs = veingine::ecs;
namespace {
constexpr Identity identities[]{{"Wood"},{"Ore"},{"Iron"},{"Tool"},{"Other"}};
constexpr ItemMass masses[]{{2},{5},{4},{3},{1}};
constexpr PrefabComponent components[][2]{
    {{&identity_schema,&identities[0]},{&item_mass_schema,&masses[0]}},
    {{&identity_schema,&identities[1]},{&item_mass_schema,&masses[1]}},
    {{&identity_schema,&identities[2]},{&item_mass_schema,&masses[2]}},
    {{&identity_schema,&identities[3]},{&item_mass_schema,&masses[3]}},
    {{&identity_schema,&identities[4]},{&item_mass_schema,&masses[4]}}};
constexpr PrefabDefinition prefabs[]{{"wood",components[0],2},{"ore",components[1],2},{"iron",components[2],2},{"tool",components[3],2},{"other",components[4],2}};
constexpr const PrefabDefinition *resources[]{prefabs,prefabs+1,prefabs+2,prefabs+3,prefabs+4};
constexpr size_t budget = 1 << 20;
void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Veinbash inventory: %s\n", label);
        exit(1);
    }
}
ecs::EcsEntity spawn(ecs::EcsWorld *w) {
    ecs::EcsEntity e{};
    check(ecs::ecs_spawn(w, {nullptr, 0}, &e) == ecs::ECS_OK, "spawn entity");
    return e;
}
uint64_t qty(InventoryLedger *l, ecs::EcsEntity e, uint32_t resource) {
    uint64_t n = UINT64_MAX;
    check(inventory_quantity(l, e, resource, &n), "query stock");
    return n;
}
uint64_t remaining(InventoryLedger *l, ecs::EcsEntity e) {
    uint64_t n = 0;
    check(inventory_deposit_remaining(l, e, &n), "query deposit");
    return n;
}
Content content() {
    Content c{};
    c.resources = resources;
    c.resource_count = sizeof(resources) / sizeof(*resources);
    return c;
}
void revision_identity(){
    auto c=content();auto *w=ecs::ecs_create({16,8,8});auto *l=inventory_create(w,&c,{16,8,budget,3});
    check(w&&l,"revision ledger");const auto owner=spawn(w),other=spawn(w),a=spawn(w),b=spawn(w),empty=spawn(w);
    const uint32_t allowed[]{4};const InventoryEquipmentSlot slots[]{{"held",allowed,1}};
    check(inventory_attach(l,a,owner,{8,20},slots,1)==INVENTORY_OK&&inventory_attach(l,b,owner,{8,20})==INVENTORY_OK&&
          inventory_attach(l,empty,owner,{8,20})==INVENTORY_OK,"revision attach");
    auto revision=[&](ecs::EcsEntity e){uint64_t r{};check(inventory_read_revision(l,owner,e,&r)&&r&&r!=UINT64_MAX,"owned live revision");return r;};
    const auto initial=revision(a),unrelated=revision(b),before_detach=revision(empty);
    check(inventory_seed(l,owner,a,{4,2})==INVENTORY_OK,"seed real commodity");
    const auto filled=revision(a);
    check(filled!=initial&&revision(b)==unrelated&&inventory_seed(l,owner,b,{0,1})==INVENTORY_OK&&revision(a)==filled,"unrelated change doesn't cancel gesture");
    uint64_t unchanged=123;check(!inventory_read_revision(l,other,a,&unchanged)&&unchanged==123,"foreign revision read denied");
    check(inventory_equip_slot(l,owner,a,0,4)==INVENTORY_OK,"actual equip revision");const auto worn=revision(a);
    check(worn!=filled&&inventory_equip_slot(l,owner,a,0,4)==INVENTORY_OK&&revision(a)==worn&&
          inventory_equip_slot(l,owner,a,0,0)==INVENTORY_TOOL&&revision(a)==worn,"no-op and rejected writes preserve revision");
    check(inventory_unequip_slot(l,owner,a,0)==INVENTORY_OK&&qty(l,a,4)==2&&revision(a)!=filled&&revision(a)!=worn,
          "fill/empty ABA changes revision without changing physical quantity");
    check(inventory_detach(l,empty,owner)==INVENTORY_OK&&!inventory_read_revision(l,owner,empty,&unchanged)&&
          inventory_attach(l,empty,owner,{8,20})==INVENTORY_OK&&revision(empty)!=before_detach,"reattach cannot recycle revision");
    check(inventory_integrity(l),"revision ledger integrity");inventory_destroy(l);ecs::ecs_destroy(w);
}
void arbitrary_equipment(){
    auto c=content();auto *w=ecs::ecs_create({16,8,8});
    auto *l=inventory_create(w,&c,{16,8,budget,3});check(w&&l,"equipment ledger");
    const auto owner=spawn(w),actor=spawn(w),recruit=spawn(w),storage=spawn(w),foreign=spawn(w),stranger=spawn(w),deposit=spawn(w);
    const uint32_t allowed[]{4};
    const InventoryEquipmentSlot slots[]{{"left",allowed,1,4},{"right",allowed,1,4}};
    check(inventory_attach(l,actor,owner,{8,20},slots,2)==INVENTORY_OK&&
          inventory_attach(l,recruit,owner,{8,20},slots,2)==INVENTORY_OK&&
          inventory_attach(l,storage,owner,{99,100})==INVENTORY_OK&&
          inventory_attach(l,foreign,stranger,{8,20},slots,2)==INVENTORY_OK&&
          inventory_add_deposit(l,deposit,1,2,4)==INVENTORY_OK,"arbitrary slot layouts");
    check(inventory_seed_slots(l,owner,actor)==INVENTORY_OK&&qty(l,actor,4)==2&&
          inventory_seed(l,owner,storage,{0,2})==INVENTORY_OK&&inventory_seed(l,owner,storage,{4,2})==INVENTORY_OK,
          "real starter units in multiple slots and available warehouse stock");
    uint32_t item{},slot{},count{};uint64_t reserved{};const InventoryEquipmentSlot *layout{};InventoryTotals totals{};
    check(inventory_equipment_layout(l,actor,&layout,&count)&&layout==slots&&count==2&&
          inventory_slot_resource(l,actor,0,&item)&&item==4&&inventory_slot_resource(l,actor,1,&item)&&item==4&&
          inventory_equipped_quantity(l,actor,4,&reserved)&&reserved==2&&
          inventory_totals(l,actor,&totals)&&totals.equipped_slots==2,"two actual units reserved");
    const ResourceAmount consume[]{{4,1}};
    check(inventory_transfer(l,owner,actor,storage,{4,1})==INVENTORY_TOOL&&
          inventory_convert(l,owner,actor,consume,1,nullptr,0)==INVENTORY_TOOL&&
          inventory_convert(l,owner,actor,consume,1,consume,1)==INVENTORY_TOOL&&qty(l,actor,4)==2,
          "reserved units cannot leave by transfer or recipe");
    inventory_finish_bootstrap(l);
    check(inventory_seed_slots(l,owner,recruit)==INVENTORY_SEALED&&qty(l,recruit,4)==0&&
          inventory_slot_resource(l,recruit,0,&item)&&item==inventory_no_item&&
          inventory_choose_slot(l,recruit,4,&slot)&&slot==0,
          "recruit has compatible empty slots, never free items");
    check(inventory_transfer_and_equip_slot(l,owner,storage,recruit,0,0)==INVENTORY_TOOL&&
          qty(l,storage,0)==2&&qty(l,recruit,0)==0&&
          inventory_transfer_and_equip_slot(l,owner,storage,recruit,0,4)==INVENTORY_OK&&qty(l,storage,4)==1&&
          qty(l,recruit,4)==1&&inventory_slot_resource(l,recruit,0,&item)&&item==4,
          "atomic storage equip: incompatible rejected, compatible real unit transferred");
    check(inventory_equip_slot(l,owner,recruit,1,4)==INVENTORY_INSUFFICIENT&&
          inventory_transfer_and_equip_slot(l,owner,storage,recruit,1,4)==INVENTORY_LIMIT&&
          qty(l,storage,4)==1&&qty(l,recruit,4)==1,"occupied pool/insufficient quantity cannot duplicate gear");
    check(inventory_unequip_slot(l,owner,actor,0)==INVENTORY_OK&&qty(l,actor,4)==2&&
          inventory_transfer(l,owner,actor,storage,{4,1})==INVENTORY_OK&&qty(l,actor,4)==1&&
          inventory_transfer_and_equip_slot(l,owner,storage,recruit,1,4)==INVENTORY_OK&&qty(l,recruit,4)==2&&
          inventory_choose_slot(l,recruit,4,&slot)&&slot==0&&inventory_integrity(l),
          "unequip keeps item; actual transfer frees shared slot; another unit equips it");
    check(inventory_equip_slot(l,owner,foreign,0,4)==INVENTORY_OWNER,"foreign actor denied");
    check(inventory_has_equipped(l,recruit,4)&&inventory_extract(l,owner,recruit,deposit,1)==INVENTORY_OK&&
          inventory_unequip_slot(l,owner,recruit,0)==INVENTORY_OK&&
          inventory_has_equipped(l,recruit,4)&&inventory_extract(l,owner,recruit,deposit,1)==INVENTORY_OK&&
          inventory_unequip_slot(l,owner,recruit,1)==INVENTORY_OK&&!inventory_has_equipped(l,recruit,4)&&
          qty(l,recruit,4)==2&&qty(l,recruit,1)==2&&inventory_integrity(l),
          "either authored slot supplies tool capability and release retains both real items");
    inventory_destroy(l);ecs::ecs_destroy(w);
    w=ecs::ecs_create({8,8,8});l=inventory_create(w,&c,{8,4,budget,1});
    const auto player=spawn(w),limited=spawn(w);
    check(inventory_attach(l,limited,player,{8,20},slots,2)==INVENTORY_OK&&
          inventory_seed_slots(l,player,limited)==INVENTORY_LIMIT&&qty(l,limited,4)==0&&
          inventory_slot_resource(l,limited,0,&item)&&item==inventory_no_item&&inventory_integrity(l),
          "starter wardrobe preflight is atomic if equipment pool exhausted");
    inventory_destroy(l);ecs::ecs_destroy(w);
}
void economy() {
    auto c = content();
    auto *w = ecs::ecs_create({32, 8, 8});
    auto *l = inventory_create(w, &c, {16, 8, budget});
    check(w && l && inventory_stats(l).allocated_bytes > 0, "create ledger");
    const auto owner = spawn(w), other_owner = spawn(w), worker = spawn(w), stock = spawn(w),
               foreign = spawn(w), deposit = spawn(w);
    const uint32_t allowed[]{3,4};
    const InventoryEquipmentSlot slots[]{{"held",allowed,2}};
    check(inventory_attach(l, worker, owner, {5, 20},slots,1) == INVENTORY_OK &&
              inventory_attach(l, stock, owner, {100, 1000}) == INVENTORY_OK &&
              inventory_attach(l, foreign, other_owner, {100, 1000}) == INVENTORY_OK &&
              inventory_add_deposit(l, deposit, 1, 10, 3) == INVENTORY_OK,
          "attach cargo warehouse and finite deposit");
    check(inventory_seed(l, owner, worker, {3, 1}) == INVENTORY_OK &&
              inventory_seed(l, owner, stock, {0, 12}) == INVENTORY_OK,
          "explicit authored starting stock");
    inventory_finish_bootstrap(l);
    check(inventory_seed(l, owner, stock, {0, 1}) == INVENTORY_SEALED &&
              inventory_extract(l, owner, worker, deposit, 1) == INVENTORY_TOOL &&
              remaining(l, deposit) == 10,
          "no magic stock or unequipped extraction");
    check(inventory_equip_slot(l, owner, worker, 0, 4) == INVENTORY_INSUFFICIENT &&
              inventory_equip_slot(l, owner, worker, 0, 3) == INVENTORY_OK &&
              inventory_extract(l, owner, worker, deposit, 2) == INVENTORY_OK && qty(l, worker, 1) == 2 &&
              remaining(l, deposit) == 8,
          "actual item enables extraction");
    InventoryTotals totals{};
    check(inventory_totals(l, worker, &totals) && totals.units == 3 && totals.mass_kg == 13 &&
              inventory_has_equipped(l,worker,3)&&totals.equipped_slots==1 && totals.stacks == 2,
          "quantity and physical mass include carried tool");
    check(inventory_extract(l, owner, worker, deposit, 2) == INVENTORY_CAPACITY && qty(l, worker, 1) == 2 &&
              remaining(l, deposit) == 8,
          "overweight extraction atomic");
    check(inventory_transfer(l, owner, worker, stock, {3, 1}) == INVENTORY_TOOL &&
              inventory_transfer(l, owner, worker, foreign, {1, 1}) == INVENTORY_OWNER &&
              qty(l, worker, 3) == 1 && qty(l, foreign, 1) == 0,
          "last equipped item and foreign stock protected");
    check(inventory_transfer(l, owner, worker, stock, {1, 2}) == INVENTORY_OK && qty(l, worker, 1) == 0 &&
              qty(l, stock, 1) == 2 && remaining(l, deposit) == 8,
          "physical transfer conserves ore");
    check(inventory_unequip_slot(l, owner, worker, 0) == INVENTORY_OK &&
              inventory_transfer(l, owner, worker, stock, {3, 1}) == INVENTORY_OK &&
              inventory_extract(l, owner, worker, deposit, 1) == INVENTORY_TOOL && qty(l, stock, 3) == 1,
          "unequip allows physical transfer; no capability remains");
    check(inventory_transfer(l, owner, stock, worker, {3, 1}) == INVENTORY_OK &&
              inventory_equip_slot(l, owner, worker, 0, 3) == INVENTORY_OK,
          "tool can be received and equipped again");
    const ResourceAmount consume[]{{1, 2}}, product[]{{2, 1}};
    check(inventory_convert(l, owner, stock, consume, 1, product, 1) == INVENTORY_OK &&
              qty(l, stock, 1) == 0 && qty(l, stock, 2) == 1 && qty(l, stock, 0) == 12,
          "recipe atomic conversion");
    check(inventory_convert(l, owner, stock, consume, 1, product, 1) == INVENTORY_INSUFFICIENT &&
              qty(l, stock, 2) == 1,
          "missing inputs no output");
    const ResourceAmount one_tool[]{{3, 1}};
    check(inventory_convert(l, owner, worker, one_tool, 1, product, 1) == INVENTORY_TOOL &&
              qty(l, worker, 3) == 1,
          "recipe cannot consume last equipped tool");
    const ResourceAmount catalyst[]{{0, 2}, {2, 1}}, return_catalyst[]{{2, 1}, {4, 3}};
    check(inventory_convert(l, owner, stock, catalyst, 2, return_catalyst, 2) == INVENTORY_OK &&
              qty(l, stock, 0) == 10 && qty(l, stock, 2) == 1 && qty(l, stock, 4) == 3,
          "merge overlapping input and output");
    const ResourceAmount duplicate[]{{0, 1}, {0, 1}};
    check(inventory_convert(l, owner, stock, duplicate, 2, product, 1) == INVENTORY_INVALID &&
              qty(l, stock, 0) == 10,
          "duplicate terms reject without consuming");
    check(inventory_detach(l, stock, owner) == INVENTORY_NOT_EMPTY && inventory_integrity(l),
          "nonempty stock cannot detach; ledger integrity");
    // All unprocessed ore plus the two already converted equals original deposit.
    check(remaining(l, deposit) + qty(l, stock, 1) + qty(l, worker, 1) + 2 == 10, "deposit conservation");
    check(inventory_unequip_slot(l, owner, worker, 0) == INVENTORY_OK &&
              inventory_transfer(l, owner, worker, stock, {3, 1}) == INVENTORY_OK &&
              inventory_detach(l, worker, owner) == INVENTORY_OK &&
              ecs::ecs_despawn(w, worker) == ecs::ECS_OK && inventory_integrity(l),
          "empty release before actor removal");
    uint64_t unchanged = 99;
    check(!inventory_quantity(l, worker, 3, &unchanged) && unchanged == 99 &&
              inventory_transfer(l, owner, stock, worker, {0, 1}) == INVENTORY_STALE,
          "stale entity rejected");
    // Simulate unauthorized direct removal: nonempty goods remain an explicit
    // orphan rather than quietly disappearing or being assigned to a reused ID.
    check(ecs::ecs_despawn(w, stock) == ecs::ECS_OK && !inventory_integrity(l), "orphan stock detected");
    const auto replacement = spawn(w);
    check(inventory_attach(l, replacement, owner, {100, 1000}) == INVENTORY_OK &&
              qty(l, replacement, 0) == 0 && !inventory_integrity(l),
          "reused entity cannot inherit orphan goods");
    inventory_destroy(l);
    ecs::ecs_destroy(w);
}
void exact_room(){
    auto c=content();auto *w=ecs::ecs_create({8,8,8});
    auto *l=inventory_create(w,&c,{8,4,budget});
    check(w&&l,"exact capacity fixture");
    const auto owner=spawn(w),a=spawn(w),deposit=spawn(w);
    const uint64_t stock=UINT64_C(9007199254740995);
    const double mass_limit=9007199254740996.;
    check(inventory_attach(l,a,owner,{UINT64_MAX,mass_limit})==INVENTORY_OK&&
          inventory_seed(l,owner,a,{4,stock})==INVENTORY_OK&&
          inventory_add_deposit(l,deposit,4,2,inventory_no_tool)==INVENTORY_OK,
          "unit stock exceeds double integer precision");
    inventory_finish_bootstrap(l);
    InventoryTotals totals{};uint64_t room{};
    check(inventory_totals(l,a,&totals)&&totals.mass_kg==mass_limit&&
          inventory_available(l,a,4,&room)&&room==1&&qty(l,a,4)==stock,
          "rounded display may appear full while ledger still fits one item");
    check(inventory_extract(l,owner,a,deposit,2)==INVENTORY_CAPACITY&&
          inventory_extract(l,owner,a,deposit,1)==INVENTORY_OK&&
          inventory_available(l,a,4,&room)&&room==0&&remaining(l,deposit)==1&&
          inventory_integrity(l),"exact capacity query and mutation agree");
    inventory_destroy(l);ecs::ecs_destroy(w);
}
void bounded() {
    auto c = content();
    auto *w = ecs::ecs_create({16, 6, 6});
    auto *l = inventory_create(w, &c, {2, 4, budget});
    check(l, "tiny bounded pool");
    const auto owner = spawn(w), a = spawn(w), b = spawn(w), deposit = spawn(w);
    check(inventory_attach(l, a, owner, {UINT64_MAX, 1e30}) == INVENTORY_OK &&
              inventory_attach(l, b, owner, {UINT64_MAX, 1e30}) == INVENTORY_OK &&
              inventory_seed(l, owner, a, {0, 2}) == INVENTORY_OK &&
              inventory_seed(l, owner, a, {1, 1}) == INVENTORY_OK,
          "fill two-stack pool");
    inventory_finish_bootstrap(l);
    check(inventory_transfer(l, owner, a, b, {0, 1}) == INVENTORY_LIMIT && qty(l, a, 0) == 2 &&
              qty(l, b, 0) == 0,
          "partial transfer needs unavailable new stack");
    check(inventory_transfer(l, owner, a, b, {0, 2}) == INVENTORY_OK && qty(l, a, 0) == 0 &&
              qty(l, b, 0) == 2 && inventory_stats(l).used_stacks == 2,
          "full pool transfer reuses freed source stack");
    const ResourceAmount in[]{{1, 1}}, two_outputs[]{{2, 1}, {4, 1}}, one_output[]{{2, 1}};
    check(inventory_convert(l, owner, a, in, 1, two_outputs, 2) == INVENTORY_LIMIT && qty(l, a, 1) == 1 &&
              qty(l, a, 2) == 0,
          "recipe unavailable stack rollback");
    check(inventory_convert(l, owner, a, in, 1, one_output, 1) == INVENTORY_OK && qty(l, a, 2) == 1 &&
              inventory_stats(l).used_stacks == 2,
          "recipe reuses consumed slot at full pool");
    check(inventory_add_deposit(l, deposit, 4, UINT64_MAX, inventory_no_tool) == INVENTORY_OK &&
              inventory_extract(l, owner, b, deposit, 1) == INVENTORY_LIMIT &&
              remaining(l, deposit) == UINT64_MAX,
          "pool-full extraction does not reduce deposit");
    // Same-resource output can increase to max quantity; checked overflow is
    // rejected before changing either actual contents or deposit.
    const ResourceAmount consume[]{{0, 2}}, produce[]{{0, UINT64_MAX}};
    check(inventory_convert(l, owner, b, consume, 1, produce, 1) == INVENTORY_OK &&
              qty(l, b, 0) == UINT64_MAX,
          "exact uint64 quantity supported");
    const ResourceAmount one[]{{0, 1}}, two[]{{0, 2}};
    check(inventory_convert(l, owner, b, one, 1, two, 1) == INVENTORY_CAPACITY &&
              qty(l, b, 0) == UINT64_MAX && inventory_integrity(l),
          "uint64 arithmetic overflow rollback");
    inventory_destroy(l);
    ecs::ecs_destroy(w);
}
void stock_rows(){
    auto c=content();auto *w=ecs::ecs_create({8,8,8});auto *l=inventory_create(w,&c,{8,4,budget});
    check(w&&l,"row fixture");const auto owner=spawn(w),other=spawn(w),stock=spawn(w),empty=spawn(w);
    check(inventory_attach(l,stock,owner,{20,100})==INVENTORY_OK&&inventory_attach(l,empty,owner,{20,100})==INVENTORY_OK&&
          inventory_seed(l,owner,stock,{4,2})==INVENTORY_OK&&inventory_seed(l,owner,stock,{1,3})==INVENTORY_OK&&
          inventory_seed(l,owner,stock,{0,1})==INVENTORY_OK,"seed out of order");
    ResourceAmount rows[5]{};InventoryTotals totals{};
    check(inventory_read_stacks(l,owner,stock,rows,5,&totals)&&totals.stacks==3&&totals.units==6&&totals.mass_kg==19&&
          rows[0].resource==0&&rows[0].quantity==1&&rows[1].resource==1&&rows[1].quantity==3&&rows[2].resource==4&&rows[2].quantity==2,
          "one-pass sorted actual rows and totals");
    InventoryTotals unchanged{};unchanged.units=123;
    check(!inventory_read_stacks(l,other,stock,rows,5,&unchanged)&&unchanged.units==123&&
          !inventory_read_stacks(l,owner,stock,rows,2,&unchanged)&&unchanged.units==123&&
          !inventory_read_stacks(l,owner,stock,nullptr,0,&unchanged)&&unchanged.units==123&&
          inventory_read_stacks(l,owner,empty,nullptr,0,&unchanged)&&unchanged.stacks==0,
          "owner and bounds rejection, empty valid, no published partial totals");
    check(inventory_transfer(l,owner,stock,empty,{1,3})==INVENTORY_OK&&
          inventory_read_stacks(l,owner,stock,rows,5,&totals)&&totals.stacks==2&&rows[1].resource==4,
          "live mutation reflected in fresh read, no stale stock rows");
    inventory_destroy(l);ecs::ecs_destroy(w);
}
void native_capacity(){
    auto c=content();auto *w=ecs::ecs_create({8,8,8});ecs::EcsComponent owner_id{},capacity_id{};
    check(w&&ecs::ecs_register(w,{sizeof(Owner),alignof(Owner),ecs::ECS_ARCHETYPE},&owner_id)==ecs::ECS_OK&&
          ecs::ecs_register(w,inventory_capacity_schema.storage,&capacity_id)==ecs::ECS_OK,"native capacity binding");
    auto *l=inventory_create(w,&c,{8,4,budget},owner_id,capacity_id);check(l,"same native capacity descriptor");
    const auto owner=spawn(w),authored=spawn(w),legacy=spawn(w);InventoryCapacity cap{4,20};
    check(ecs::ecs_add(w,authored,capacity_id,&cap)==ecs::ECS_OK&&
          inventory_attach(l,authored,owner,{5,20})==INVENTORY_INVALID&&!ecs::ecs_has(w,authored,owner_id)&&
          inventory_attach(l,authored,owner,cap)==INVENTORY_OK&&inventory_attach(l,legacy,owner,{8,20})==INVENTORY_OK,
          "reject mismatched authored capability, no duplicate capacity source");
    check(inventory_seed(l,owner,authored,{0,2})==INVENTORY_OK,"actual stock");
    cap.units=2;
    check(ecs::ecs_set(w,authored,capacity_id,&cap)==ecs::ECS_OK,"change native capacity");
    uint64_t room{};InventoryTotals totals{};
    check(inventory_available(l,authored,0,&room)&&room==0&&inventory_totals(l,authored,&totals)&&totals.capacity.units==2,
          "ledger immediately observes actual native capacity");
    cap.units=1;
    check(ecs::ecs_set(w,authored,capacity_id,&cap)==ecs::ECS_OK&&!inventory_totals(l,authored,&totals)&&
          !inventory_integrity(l),"invalid external capacity shrink detected, not silently compensated");
    cap.units=2;
    check(ecs::ecs_set(w,authored,capacity_id,&cap)==ecs::ECS_OK&&qty(l,authored,0)==2&&inventory_integrity(l),
          "restoring valid capacity proves rejected shrink did not lose stock");
    inventory_finish_bootstrap(l);
    check(inventory_transfer(l,owner,authored,legacy,{0,2})==INVENTORY_OK&&inventory_detach(l,authored,owner)==INVENTORY_OK&&
          ecs::ecs_has(w,authored,capacity_id),"detach stock preserves prefab-owned capacity");
    const ResourceAmount consume[]{ {0,2} };
    check(inventory_convert(l,owner,legacy,consume,1,nullptr,0)==INVENTORY_OK&&inventory_detach(l,legacy,owner)==INVENTORY_OK&&
          !ecs::ecs_has(w,legacy,capacity_id)&&inventory_integrity(l),"detach removes only ledger-created legacy capacity");
    inventory_destroy(l);ecs::ecs_destroy(w);
}
void ownership_capture(){
    auto c=content();auto *w=ecs::ecs_create({8,8,8});ecs::EcsComponent owner_id{};
    check(w&&ecs::ecs_register(w,{sizeof(Owner),alignof(Owner),ecs::ECS_ARCHETYPE},&owner_id)==ecs::ECS_OK,"shared owner component");
    auto *l=inventory_create(w,&c,{8,4,budget},owner_id);check(l,"inventory bound to actual Owner");
    const auto old=spawn(w),next=spawn(w),captured=spawn(w),destination=spawn(w);
    check(inventory_attach(l,captured,old,{8,20})==INVENTORY_OK&&inventory_attach(l,destination,next,{8,20})==INVENTORY_OK&&inventory_seed(l,old,captured,{0,3})==INVENTORY_OK,"capturable actual inventory");
    inventory_finish_bootstrap(l);const Owner changed{next};
    check(ecs::ecs_set(w,captured,owner_id,&changed)==ecs::ECS_OK&&inventory_transfer(l,old,captured,destination,{0,1})==INVENTORY_OWNER&&
          inventory_transfer(l,next,captured,destination,{0,2})==INVENTORY_OK&&qty(l,captured,0)==1&&qty(l,destination,0)==2&&inventory_integrity(l),"shared ownership changes instantly invalidate old inventory authority");
    inventory_destroy(l);ecs::ecs_destroy(w);
}
void unique_starter(){
    constexpr char source[]=R"LUA(return {version=3,prefabs={
      {id='ore',components={item_mass={unit_mass=1}}},
      {id='relic',components={item_mass={unit_mass=2},instance_item={},durability={current=100,maximum=100}}},
      {id='worker',components={motion={speed=1,radius=.2},inventory_capacity={units=5,mass_kg=10}}},
      {id='hall',components={footprint={width=1,depth=1}}}},
      map={columns=4,rows=4,cell_size=2,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},starts={{id='a',building='hall',x=-3,z=-3}}}})LUA";
    Content c{};char error[128]{};check(content_load(&c,source,sizeof(source)-1,{64,65536,1<<20,65536,100000},error,sizeof(error)),error);
    uint32_t ore{},relic{};check(content_find_resource(c,"ore",&ore)&&content_find_resource(c,"relic",&relic),"starter authored resource keys");
    const InventoryEquipmentSlot slots[]{{"a",&ore,1,ore},{"b",&relic,1,relic},{"c",&relic,1,relic}};
    InventoryConfig cfg{16,8,budget};cfg.max_instances=2;
    World no_identity{};check(world_create(&no_identity,&c,{{32,48,48},1<<20}),"explicit no identity world");
    check(!inventory_create(no_identity.ecs,&c,cfg,no_identity.owner,no_identity.inventory_capacity,&no_identity),"unique items require actual stable identity index");world_destroy(&no_identity);
    World w{};check(world_create(&w,&c,{{32,48,48},1<<20,1<<20}),"unique starter authority");
    auto *l=inventory_create(w.ecs,&c,cfg,w.owner,w.inventory_capacity,&w);check(l,"starter ledger");
    const auto owner=spawn(w.ecs),bad=spawn(w.ecs),src=spawn(w.ecs),dst=spawn(w.ecs),blocked=spawn(w.ecs);
    check(inventory_attach(l,bad,owner,{3,4},slots,3)==INVENTORY_OK&&inventory_attach(l,src,owner,{5,8},slots,3)==INVENTORY_OK&&
          inventory_attach(l,dst,owner,{3,6},slots,3)==INVENTORY_OK&&inventory_attach(l,blocked,owner,{5,8},slots,3)==INVENTORY_OK,"actual mixed starter slots including failing mass capacity");
    veingine::ecsdb::SnapshotEntity addresses[32]{};uint32_t count{};uint64_t issued{},after{};
    const auto live=ecs::ecs_entity_count(w.ecs);
    check(world_identity_collect(w,addresses,32,&count,&issued)&&inventory_seed_slots(l,owner,bad)==INVENTORY_CAPACITY&&
          ecs::ecs_entity_count(w.ecs)==live&&world_identity_collect(w,addresses,32,&count,&after)&&after==issued&&
          qty(l,bad,ore)==0&&qty(l,bad,relic)==0&&inventory_stats(l).used_instances==0&&inventory_integrity(l),
          "failed actual staged spawn mass rollback leaves zero stock, instances and identity watermark");
    for(uint32_t slot=0;slot<3;++slot){uint32_t resource{};ecs::EcsEntity item{};check(inventory_slot_resource(l,bad,slot,&resource)&&resource==inventory_no_item&&inventory_slot_instance(l,bad,slot,&item)&&!item.generation,"failed starter reserves no slots");}
    check(inventory_seed_slots(l,owner,src)==INVENTORY_OK&&inventory_integrity(l),"atomic mixed unique starter publication");
    ecs::EcsEntity a{},b{},commodity{};check(inventory_slot_instance(l,src,0,&commodity)&&!commodity.generation&&
          inventory_slot_instance(l,src,1,&a)&&inventory_slot_instance(l,src,2,&b)&&a.generation&&b.generation&&a!=b&&
          world_identity(w,a)==issued+1&&world_identity(w,b)==issued+2&&qty(l,src,ore)==1&&qty(l,src,relic)==2&&
          world_identity_collect(w,addresses,32,&count,&after)&&after==issued+2,"stable identities published in authored slot order, no aggregate double count");
    const auto old_count=ecs::ecs_entity_count(w.ecs);check(inventory_seed_slots(l,owner,src)==INVENTORY_INVALID&&inventory_seed_slots(l,owner,blocked)==INVENTORY_LIMIT&&
          ecs::ecs_entity_count(w.ecs)==old_count&&world_identity_collect(w,addresses,32,&count,&after)&&after==issued+2&&qty(l,blocked,ore)==0&&qty(l,blocked,relic)==0,"duplicate or instance pool exhaustion leaves stock/identity unchanged");
    check(inventory_damage_instance(l,owner,a,27)==INVENTORY_OK&&inventory_unequip_slot(l,owner,src,1)==INVENTORY_OK&&
          inventory_seed(l,owner,dst,{ore,1})==INVENTORY_OK&&inventory_equip_slot(l,owner,dst,0,ore)==INVENTORY_OK&&
          inventory_transfer_and_equip_instance(l,owner,a,dst,0)==INVENTORY_TOOL&&qty(l,src,relic)==2&&qty(l,dst,relic)==0,
          "incompatible/occupied target does not relocate exact item");
    check(inventory_transfer_and_equip_instance(l,owner,a,dst,1)==INVENTORY_OK&&inventory_slot_instance(l,dst,1,&commodity)&&commodity==a&&
          inventory_transfer_and_equip_instance(l,owner,b,dst,2)==INVENTORY_TOOL,"transfer+equip is one exact reservation; worn source cannot transfer");
    check(inventory_unequip_slot(l,owner,src,2)==INVENTORY_OK&&inventory_transfer_and_equip_instance(l,owner,b,dst,1)==INVENTORY_TOOL&&
          inventory_slot_instance(l,dst,1,&commodity)&&commodity==a&&qty(l,src,relic)==1&&qty(l,dst,relic)==1,"occupied compatible slot refuses other physical item");
    ItemInstanceView av{},bv{};const auto before_seal=inventory_stats(l).allocated_bytes;
    check(inventory_instance_view(l,a,&av)&&av.container==dst&&av.slot==1&&av.durability==73&&inventory_instance_view(l,b,&bv)&&bv.container==src&&bv.slot==inventory_no_item&&bv.durability==100&&
          world_identity(w,a)==issued+1&&world_identity(w,b)==issued+2,"physical per-piece condition and stable identity survive transfer");
    inventory_finish_bootstrap(l);check(inventory_stats(l).allocated_bytes<before_seal&&inventory_seed_slots(l,owner,blocked)==INVENTORY_SEALED&&inventory_integrity(l),"cold scratch freed at seal, no later grants");
    inventory_destroy(l);world_destroy(&w);
    World exhausted{};check(world_create(&exhausted,&c,{{16,48,48},1<<20,1<<20}),"entity/identity limit world");
    l=inventory_create(exhausted.ecs,&c,cfg,exhausted.owner,exhausted.inventory_capacity,&exhausted);check(l,"limited ledger");
    const auto o=spawn(exhausted.ecs),container_id=spawn(exhausted.ecs);
    check(inventory_attach(l,container_id,o,{5,8},slots,3)==INVENTORY_OK,"limited starter attach");
    while(ecs::ecs_entity_count(exhausted.ecs)+1<exhausted.max_entities)spawn(exhausted.ecs);
    check(inventory_seed_slots(l,o,container_id)==INVENTORY_LIMIT&&qty(l,container_id,ore)==0&&qty(l,container_id,relic)==0&&inventory_integrity(l),"insufficient ECS entity capacity is atomic");
    inventory_destroy(l);world_destroy(&exhausted);
    // A separate unpublished candidate with a used-up stable-ID watermark
    // exercises the exact identity capacity check rather than ECS slots.
    uint64_t scratch[1]{};
    check(world_create(&exhausted,&c,{{16,48,48},1<<20,1<<20}),"identity-only limit world");
    l=inventory_create(exhausted.ecs,&c,cfg,exhausted.owner,exhausted.inventory_capacity,&exhausted);check(l,"identity-only ledger");
    const auto o2=spawn(exhausted.ecs),container2=spawn(exhausted.ecs);
    check(inventory_attach(l,container2,o2,{5,8},slots,3)==INVENTORY_OK&&world_identity_restore(exhausted,nullptr,0,UINT64_MAX,scratch,1)&&
          inventory_seed_slots(l,o2,container2)==INVENTORY_LIMIT&&world_identity_collect(exhausted,addresses,32,&count,&after)&&after==UINT64_MAX&&qty(l,container2,ore)==0&&qty(l,container2,relic)==0&&inventory_integrity(l),"stable identity exhausted before any item/stock publication");
    inventory_destroy(l);world_destroy(&exhausted);content_destroy(&c);
    puts("Unique starter: mixed batch, private rollback, exact item transfer+equip, stable ID and seal PASS");
}
void unique_items(){
    constexpr char source[]=R"LUA(return {version=3,prefabs={
      {id='ore',components={item_mass={unit_mass=1}}},
      {id='relic',components={item_mass={unit_mass=2},instance_item={},durability={current=100,maximum=100}}},
      {id='worker',components={motion={speed=1,radius=.2},inventory_capacity={units=5,mass_kg=10}}},
      {id='hall',components={footprint={width=1,depth=1}}}},
      map={columns=4,rows=4,cell_size=2,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},starts={{id='a',building='hall',x=-3,z=-3}}}})LUA";
    Content c{};char error[128]{};check(content_load(&c,source,sizeof(source)-1,{64,65536,1<<20,65536,100000},error,sizeof(error)),error);
    World w{};check(world_create(&w,&c,{{32,48,48},1<<20,1<<20}),"actual instance world");
    InventoryConfig cfg{16,8,budget};cfg.max_instances=2;
    auto *l=inventory_create(w.ecs,&c,cfg,w.owner,w.inventory_capacity,&w);check(l,"same native instance ledger");
    const auto owner=spawn(w.ecs),foreign=spawn(w.ecs),src=spawn(w.ecs),dst=spawn(w.ecs),other=spawn(w.ecs);
    uint32_t ore{},relic{};check(content_find_resource(c,"ore",&ore)&&content_find_resource(c,"relic",&relic),"actual resource keys");
    const InventoryEquipmentSlot slots[]{{"left",&relic,1},{"right",&relic,1}};
    check(inventory_attach(l,src,owner,{5,10},slots,2)==INVENTORY_OK&&inventory_attach(l,dst,owner,{2,4},slots,2)==INVENTORY_OK&&
          inventory_attach(l,other,foreign,{5,10},slots,2)==INVENTORY_OK&&inventory_seed(l,owner,src,{ore,2})==INVENTORY_OK,
          "mixed real inventory and arbitrary slots");
    ecs::EcsEntity a{},b{},blocked{};
    check(inventory_seed(l,owner,src,{relic,1})==INVENTORY_INVALID&&
          inventory_seed_instance(l,owner,src,relic,&a)==INVENTORY_OK&&inventory_seed_instance(l,owner,src,relic,&b)==INVENTORY_OK&&a!=b&&
          inventory_seed_instance(l,owner,src,relic,&blocked)==INVENTORY_LIMIT&&!blocked.generation,
          "unique identity not represented as a stack and explicit instance budget");
    uint64_t before_wear{},after_wear{};check(inventory_read_revision(l,owner,src,&before_wear),"unworn wear revision baseline");
    check(world_prefab(w,a)==c.resources[relic]&&world_prefab(w,b)==c.resources[relic]&&
          world_identity(w,a)&&world_identity(w,b)&&world_identity(w,a)!=world_identity(w,b)&&world_resolve_identity(w,world_identity(w,a))==a&&
          inventory_damage_instance(l,owner,a,40)==INVENTORY_OK&&inventory_damage_instance(l,owner,b,10)==INVENTORY_OK,
          "actual native durability per item");
    check(inventory_read_revision(l,owner,src,&after_wear)&&after_wear!=before_wear&&inventory_damage_instance(l,owner,b,0)==INVENTORY_OK&&
          inventory_read_revision(l,owner,src,&before_wear)&&before_wear==after_wear,"unworn durability changes revision; zero wear is not a change");
    InventoryTotals totals{};ResourceAmount rows[2]{};ItemInstanceView items[2]{};uint32_t count{};
    check(inventory_read_stacks(l,owner,src,rows,2,&totals)&&totals.units==4&&totals.mass_kg==6&&totals.stacks==2&&totals.instances==2&&
          rows[0].resource==ore&&rows[0].quantity==2&&rows[1].resource==relic&&rows[1].quantity==2&&
          inventory_read_instances(l,owner,src,items,2,&count)&&count==2&&items[0].entity==a&&items[0].durability==60&&items[1].entity==b&&items[1].durability==90,
          "derived aggregate rows and exact unique identities coexist");
    const uint64_t stable_b=world_identity(w,b);
    inventory_finish_bootstrap(l);
    check(inventory_equip_instance(l,owner,a,0)==INVENTORY_OK&&inventory_equip_instance(l,owner,b,1)==INVENTORY_OK&&
          inventory_transfer_instance(l,owner,a,dst)==INVENTORY_TOOL&&inventory_transfer(l,owner,src,dst,{relic,1})==INVENTORY_INVALID&&
          inventory_transfer_instance(l,foreign,a,other)==INVENTORY_OWNER&&
          inventory_damage_instance(l,owner,a,60)==INVENTORY_OK&&inventory_has_equipped(l,src,relic),
          "same prefab distinct slots and broken item cannot duplicate or move reserved identity");
    const auto release_right=[](void *,uint32_t slot){return slot==1;};ItemInstanceView released{},retained{};
    check(inventory_release_matching_slots(l,foreign,src,release_right,nullptr)==INVENTORY_OWNER&&
          inventory_instance_view(l,b,&released)&&released.slot==1&&
          inventory_release_matching_slots(l,owner,src,release_right,nullptr)==INVENTORY_OK&&
          inventory_instance_view(l,b,&released)&&released.container==src&&released.slot==UINT32_MAX&&released.durability==90&&
          inventory_instance_view(l,a,&retained)&&retained.container==src&&retained.slot==0&&retained.durability==0&&
          world_identity(w,b)==stable_b&&inventory_integrity(l),
          "batch capability release preserves exact unique item, durability and unaffected reservation; foreign preflight changes nothing");
    check(!inventory_has_equipped(l,src,relic)&&inventory_transfer_instance(l,owner,b,dst)==INVENTORY_OK&&
          inventory_equip_instance(l,owner,b,0)==INVENTORY_OK&&inventory_has_equipped(l,dst,relic),
          "actual healthy instance moved and equipped; only broken old instance remains");
    ItemInstanceView state{};
    check(inventory_instance_view(l,b,&state)&&state.container==dst&&state.slot==0&&state.durability==90&&
          inventory_unequip_slot(l,owner,src,0)==INVENTORY_OK&&inventory_transfer_instance(l,owner,a,dst)==INVENTORY_OK&&
          inventory_totals(l,dst,&totals)&&totals.units==2&&totals.mass_kg==4&&
          inventory_transfer(l,owner,src,dst,{ore,1})==INVENTORY_CAPACITY&&inventory_instance_view(l,a,&state)&&
          state.container==dst&&state.durability==0&&inventory_integrity(l),
          "mixed capacity includes actual unique mass and keeps both item identities unchanged");
    check(inventory_detach(l,dst,owner)==INVENTORY_NOT_EMPTY,"cannot remove container with unique entities");
    const Corpse dead{1,false};const Motion mover{1,.2f};
    check(ecs::ecs_add(w.ecs,dst,w.corpse,&dead)==ecs::ECS_OK&&ecs::ecs_add(w.ecs,other,w.motion,&mover)==ecs::ECS_OK&&
          inventory_loot_instance(l,w,foreign,b,other)==INVENTORY_OK&&inventory_instance_view(l,b,&state)&&
          state.container==other&&state.slot==UINT32_MAX&&state.durability==90&&world_identity(w,b)==stable_b&&world_resolve_identity(w,stable_b)==b&&
          inventory_instance_view(l,a,&state)&&state.container==dst&&state.durability==0&&inventory_integrity(l),
          "actual corpse slot transfers exact healthy item cross-owner without changing durability or re-equipping");
    check(inventory_transfer_instance(l,owner,b,src)==INVENTORY_OWNER&&
          inventory_equip_instance(l,foreign,b,1)==INVENTORY_OK&&inventory_has_equipped(l,other,relic),
          "ownership derived from recipient container and no prior-owner authority");

    inventory_destroy(l);world_destroy(&w);content_destroy(&c);
}
void physical_slots_and_bags(){
    constexpr char source[]=R"LUA(return {version=3,prefabs={
      {id='ore',components={item_mass={unit_mass=2}}},
      {id='bag',components={item_mass={unit_mass=1},instance_item={},inventory_capacity={units=3,mass_kg=6},durability={current=100,maximum=100}}},
      {id='tool',components={item_mass={unit_mass=3},instance_item={}}},
      {id='body',components={motion={speed=1,radius=.2}}},
      {id='hall',components={footprint={width=1,depth=1}}}},
      map={columns=4,rows=4,cell_size=2,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},starts={{id='a',building='hall',x=-3,z=-3}}}})LUA";
    Content c{};char error[128]{};
    check(content_load(&c,source,sizeof(source)-1,{64,65536,1<<20,65536,100000},error,sizeof(error)),error);
    World w{};check(world_create(&w,&c,{{48,64,96},1<<20,1<<20}),"physical native world");
    InventoryConfig cfg{16,8,budget};cfg.max_instances=3;
    auto *l=inventory_create(w.ecs,&c,cfg,w.owner,w.inventory_capacity,&w);check(l,"physical ledger");
    const auto owner=spawn(w.ecs),foreign=spawn(w.ecs),stock=spawn(w.ecs),tight=spawn(w.ecs),foreign_stock=spawn(w.ecs);
    const auto rejected=spawn(w.ecs),deposit=spawn(w.ecs);
    ecs::EcsEntity a{},b{};uint32_t body{};
    check(content_find_actor(c,"body",&body)&&world_spawn_prefab(w,*c.actors[body],{nullptr,0},1,&a)==ecs::ECS_OK&&
          world_spawn_prefab(w,*c.actors[body],{nullptr,0},1,&b)==ecs::ECS_OK,"actual capacity-free actor prefab");
    uint32_t bag{},ore{},tool{};
    check(content_find_resource(c,"bag",&bag)&&content_find_resource(c,"ore",&ore)&&content_find_resource(c,"tool",&tool),"actual authored material keys");
    const InventoryEquipmentSlot slots[]{{"back",&bag,1},{"grip",&tool,1}};
    const InventoryEquipmentSlot loose[]{{"fake",&ore,1}};
    check(inventory_attach(l,stock,owner,{20,40})==INVENTORY_OK&&inventory_attach(l,tight,owner,{20,6})==INVENTORY_OK&&
          inventory_attach(l,foreign_stock,foreign,{20,40})==INVENTORY_OK&&
          inventory_attach_slots(l,a,owner,slots,2)==INVENTORY_OK&&inventory_attach_slots(l,b,owner,slots,2)==INVENTORY_OK&&
          !ecs::ecs_has(w.ecs,a,w.inventory_capacity)&&!ecs::ecs_has(w.ecs,b,w.inventory_capacity)&&
          inventory_attach_slots(l,rejected,owner,loose,1)==INVENTORY_INVALID&&!inventory_has_container(l,rejected)&&
          inventory_attach(l,a,owner,{20,40})==INVENTORY_INVALID&&!ecs::ecs_has(w.ecs,a,w.inventory_capacity)&&
          inventory_add_deposit(l,deposit,ore,4,inventory_no_tool)==INVENTORY_OK,
          "only physical roots have unique equipment sockets, no capacity or magical commodity slots");
    InventoryTotals total{};uint64_t room{};
    check(inventory_totals(l,a,&total)&&total.units==0&&!total.capacity.units&&inventory_available(l,a,ore,&room)&&!room&&
          inventory_seed(l,owner,a,{ore,1})==INVENTORY_CAPACITY&&inventory_seed(l,owner,stock,{ore,4})==INVENTORY_OK&&
          inventory_extract(l,owner,a,deposit,1)==INVENTORY_CAPACITY&&remaining(l,deposit)==4,
          "naked body cannot receive or extract loose material");
    ecs::EcsEntity first{},second{},held{},bad{};
    check(inventory_seed_instance(l,owner,stock,bag,&bad)==INVENTORY_INVALID&&
          inventory_seed_container_instance(l,owner,stock,bag,&first)==INVENTORY_OK&&
          inventory_seed_container_instance(l,owner,stock,bag,&second)==INVENTORY_OK&&
          inventory_seed_instance(l,owner,stock,tool,&held)==INVENTORY_OK&&first!=second&&
          ecs::ecs_has(w.ecs,first,w.inventory_capacity)&&!ecs::ecs_has(w.ecs,first,w.owner)&&
          inventory_has_container(l,first)&&inventory_has_container(l,second)&&inventory_seed_slots(l,owner,a)==INVENTORY_INVALID,
          "capacity comes from two independent physical instances, not duplicated actor components");
    const auto stable=world_identity(w,first);uint64_t r1{},r2{};
    check(stable&&inventory_read_revision(l,owner,first,&r1)&&
          inventory_transfer_instance(l,owner,first,a)==INVENTORY_CAPACITY&&
          inventory_transfer_and_equip_instance(l,owner,first,a,0)==INVENTORY_OK&&
          inventory_transfer_and_equip_instance(l,owner,second,a,0)==INVENTORY_TOOL&&
          inventory_transfer_and_equip_instance(l,owner,second,b,0)==INVENTORY_OK&&
          inventory_transfer_and_equip_instance(l,owner,held,a,1)==INVENTORY_OK&&
          inventory_read_revision(l,owner,first,&r2)&&r1!=r2,
          "exact compatible empty slot attaches physical bag or tool without loose intermediary");
    auto revision=[&](ecs::EcsEntity e){uint64_t r{};check(inventory_read_revision(l,owner,e,&r),"scope revision");return r;};
    auto move=[&](ecs::EcsEntity item,ecs::EcsEntity src,uint32_t slot,ecs::EcsEntity dst,uint32_t target=inventory_no_item){
        return inventory_move_equipped_instance(l,owner,item,src,slot,revision(src),dst,target,revision(dst));
    };
    inventory_finish_bootstrap(l);
    const auto before_a=revision(a),before_b=revision(b);
    check(inventory_transfer(l,owner,stock,first,{ore,3})==INVENTORY_OK&&qty(l,first,ore)==3&&qty(l,second,ore)==0&&
          inventory_totals(l,a,&total)&&total.units==2&&total.mass_kg==10&&total.equipped_slots==2&&!total.capacity.units&&
          inventory_totals(l,first,&total)&&total.units==3&&total.mass_kg==6&&total.capacity.units==3&&
          revision(a)!=before_a&&revision(b)==before_b&&inventory_available(l,first,ore,&room)&&!room,
          "bag contents exact, disjoint, root mass includes real load once; unrelated root unchanged");
    const auto loaded_a=revision(a),loaded_bag=revision(first),remaining_stock=qty(l,stock,ore);
    const ResourceAmount consume[]{{ore,1}};
    const auto release_back=[](void *,uint32_t slot){return slot==0;};
    check(inventory_transfer(l,owner,stock,first,{ore,1})==INVENTORY_CAPACITY&&
          inventory_transfer(l,owner,stock,a,{ore,1})==INVENTORY_CAPACITY&&
          inventory_transfer(l,foreign,foreign_stock,first,{ore,1})==INVENTORY_OWNER&&
          !inventory_read_revision(l,foreign,first,&r1)&&
          inventory_unequip_slot(l,owner,a,0)==INVENTORY_TOOL&&inventory_detach(l,first,owner)==INVENTORY_INVALID&&
          inventory_convert(l,owner,a,consume,1,nullptr,0)==INVENTORY_CAPACITY&&
          inventory_preflight_release_matching_slots(l,owner,a,release_back,nullptr)==INVENTORY_TOOL&&
          inventory_release_matching_slots(l,owner,a,release_back,nullptr)==INVENTORY_TOOL&&
          inventory_transfer_instance(l,owner,first,first)==INVENTORY_TOOL&&
          move(first,a,0,second)==INVENTORY_CAPACITY&&move(first,a,0,tight)==INVENTORY_CAPACITY&&
          revision(a)==loaded_a&&revision(first)==loaded_bag&&qty(l,stock,ore)==remaining_stock&&qty(l,first,ore)==3&&
          inventory_integrity(l),"reject overflow, foreign, phantom unwear, self/nesting, and filled bag too heavy for warehouse");
    check(inventory_damage_instance(l,owner,first,17)==INVENTORY_OK&&revision(first)!=loaded_bag&&revision(a)!=loaded_a&&
          revision(b)==before_b,"per-instance wear invalidates exact bag and root only");
    const auto old_source=revision(a),old_dest=revision(stock);
    check(move(first,a,0,stock)==INVENTORY_OK&&qty(l,first,ore)==3&&
          inventory_totals(l,stock,&total)&&total.mass_kg==9&&inventory_totals(l,a,&total)&&total.mass_kg==3&&
          inventory_transfer(l,owner,first,stock,{ore,1})==INVENTORY_CAPACITY&&
          inventory_transfer(l,owner,stock,first,{ore,1})==INVENTORY_CAPACITY&&
          inventory_transfer_and_equip_instance(l,owner,first,a,0)==INVENTORY_OK&&
          inventory_move_equipped_instance(l,owner,first,a,0,old_source,stock,inventory_no_item,old_dest)==INVENTORY_STALE,
          "full bag moves whole, warehouse mass includes contents, stale ABA transaction rejected");
    ItemInstanceView state{};
    check(inventory_instance_view(l,first,&state)&&state.container==a&&state.slot==0&&state.durability==83&&world_identity(w,first)==stable&&
          inventory_transfer(l,owner,first,second,{ore,2})==INVENTORY_OK&&qty(l,first,ore)==1&&qty(l,second,ore)==2&&
          inventory_totals(l,a,&total)&&total.mass_kg==6&&inventory_totals(l,b,&total)&&total.mass_kg==5&&
          inventory_integrity(l),"exact identity/durability/contents preserved and mass conserved across two worn bags");
    uint32_t rows{};
    const auto visit=[](void *ctx,const InventorySaveNative &){++*static_cast<uint32_t *>(ctx);return true;};
    check(!inventory_save_visit(l,w,visit,&rows)&&rows==0,"unsupported physical profile rejects save before writing any rows");
    // Root owner is the only source of truth for the bag; no copied Owner.
    const Owner takeover{foreign};check(ecs::ecs_set(w.ecs,a,w.owner,&takeover)==ecs::ECS_OK&&
          !inventory_read_revision(l,owner,first,&r1)&&inventory_read_revision(l,foreign,first,&r1)&&
          inventory_transfer(l,owner,first,second,{ore,1})==INVENTORY_OWNER&&
          inventory_transfer(l,foreign,first,foreign_stock,{ore,1})==INVENTORY_OK&&qty(l,first,ore)==0&&
          inventory_integrity(l),"bag authority follows real owner dynamically");
    inventory_destroy(l);world_destroy(&w);content_destroy(&c);
    puts("Physical inventory pilot: slot-only body, distinct capacity-bearing bags, exact worn transfers, conservation and reject gates PASS");
}
} // namespace
int main() {
    auto c = content();
    auto *w = ecs::ecs_create({2, 3, 2});
    check(w && !inventory_create(w, &c, {10, 10, 1}) && !inventory_create(w, &c, {0, 10, budget}),
          "explicit bounded config validation");
    ecs::ecs_destroy(w);
    revision_identity();
    stock_rows();
    ownership_capture();
    native_capacity();
    arbitrary_equipment();
    unique_items();
    unique_starter();
    physical_slots_and_bags();
    economy();
    bounded();
    exact_room();
    puts("Veinbash inventory: finite extraction, actual tools, exact quantities, atomic transfer/recipe, "
         "owner/stale and pool verified");
}
