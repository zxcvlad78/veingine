#pragma once
#include "simulation/economy/inventory.hpp"
namespace veingine::examples::veinbash {
struct MatchRuntime;
namespace client {
// UI-only semantic identity, never an inventory copy used to mutate stock.
enum class InventoryRowKind:uint8_t {none,commodity,instance,slot};
struct InventoryRowKey {InventoryRowKind kind{};uint64_t id{};};
inline bool operator==(InventoryRowKey a,InventoryRowKey b){return a.kind==b.kind&&a.id==b.id;}
struct InventoryRow {
    InventoryRowKey key{};uint64_t quantity{},identity{};
    uint32_t resource{inventory_no_item},slot{UINT32_MAX},durability{},maximum{};
};
struct InventoryModel {
    ecs::EcsEntity owner{},target{};
    uint64_t target_identity{},revision{1};
    InventoryTotals totals{};
    InventoryRow *rows{};uint32_t count{},capacity{},carried_count{};
    ResourceAmount *stacks{};uint32_t stack_capacity{};
    ItemInstanceView *instances{};uint32_t instance_capacity{};
    const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
};
bool inventory_model_access(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity target);
void inventory_model_destroy(InventoryModel &);
bool inventory_model_refresh(InventoryModel &,const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity target);
const InventoryRow *inventory_model_find(const InventoryModel &,InventoryRowKey);
enum class InventoryAction:uint8_t {none,equip,unequip};
InventoryAction inventory_model_action(const InventoryModel &,const MatchRuntime &,InventoryRowKey item,InventoryRowKey slot);
InventoryStatus inventory_model_execute(const InventoryModel &,MatchRuntime &,InventoryRowKey item,InventoryRowKey slot,InventoryAction expected);
}
}
