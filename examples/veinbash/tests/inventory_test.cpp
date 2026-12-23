#include "content/content.hpp"
#include "simulation/economy/inventory.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::examples::veinbash;
namespace ecs = veingine::ecs;
namespace {
constexpr ResourceDef resources[]{
    {"wood", "Wood", 2}, {"ore", "Ore", 5}, {"iron", "Iron", 4}, {"tool", "Tool", 3}, {"other", "Other", 1}};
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
void economy() {
    auto c = content();
    auto *w = ecs::ecs_create({32, 8, 8});
    auto *l = inventory_create(w, &c, {16, 8, budget});
    check(w && l && inventory_stats(l).allocated_bytes > 0, "create ledger");
    const auto owner = spawn(w), other_owner = spawn(w), worker = spawn(w), stock = spawn(w),
               foreign = spawn(w), deposit = spawn(w);
    check(inventory_attach(l, worker, owner, {5, 20}) == INVENTORY_OK &&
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
    check(inventory_equip(l, owner, worker, 4) == INVENTORY_INSUFFICIENT &&
              inventory_equip(l, owner, worker, 3) == INVENTORY_OK &&
              inventory_extract(l, owner, worker, deposit, 2) == INVENTORY_OK && qty(l, worker, 1) == 2 &&
              remaining(l, deposit) == 8,
          "actual item enables extraction");
    InventoryTotals totals{};
    check(inventory_totals(l, worker, &totals) && totals.units == 3 && totals.mass_kg == 13 &&
              totals.equipped == 3 && totals.stacks == 2,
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
    check(inventory_unequip(l, owner, worker) == INVENTORY_OK &&
              inventory_transfer(l, owner, worker, stock, {3, 1}) == INVENTORY_OK &&
              inventory_extract(l, owner, worker, deposit, 1) == INVENTORY_TOOL && qty(l, stock, 3) == 1,
          "unequip allows physical transfer; no capability remains");
    check(inventory_transfer(l, owner, stock, worker, {3, 1}) == INVENTORY_OK &&
              inventory_equip(l, owner, worker, 3) == INVENTORY_OK,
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
    check(inventory_unequip(l, owner, worker) == INVENTORY_OK &&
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
} // namespace
int main() {
    auto c = content();
    auto *w = ecs::ecs_create({2, 3, 2});
    check(w && !inventory_create(w, &c, {10, 10, 1}) && !inventory_create(w, &c, {0, 10, budget}),
          "explicit bounded config validation");
    ecs::ecs_destroy(w);
    economy();
    bounded();
    exact_room();
    puts("Veinbash inventory: finite extraction, actual tools, exact quantities, atomic transfer/recipe, "
         "owner/stale and pool verified");
}
