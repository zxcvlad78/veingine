#include "content/content.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/world/world.hpp"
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
} // namespace
int main() {
    auto c = content();
    auto *w = ecs::ecs_create({2, 3, 2});
    check(w && !inventory_create(w, &c, {10, 10, 1}) && !inventory_create(w, &c, {0, 10, budget}),
          "explicit bounded config validation");
    ecs::ecs_destroy(w);
    stock_rows();
    ownership_capture();
    native_capacity();
    arbitrary_equipment();
    economy();
    bounded();
    exact_room();
    puts("Veinbash inventory: finite extraction, actual tools, exact quantities, atomic transfer/recipe, "
         "owner/stale and pool verified");
}
