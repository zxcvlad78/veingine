#pragma once
#include "simulation/economy/inventory.hpp"
namespace veingine::examples::veinbash {
struct MatchRuntime;
namespace client {
// UI-only semantic identity, never an inventory copy used to mutate stock.
enum class InventoryRowKind:uint8_t {none,commodity,instance,slot,ground_stack,ground_item,container_header,container_stock,container_item,storage_header,storage_item,corpse_header,corpse_slot};
struct InventoryRowKey {InventoryRowKind kind{};uint64_t id{};uint32_t resource{};};
inline bool operator==(InventoryRowKey a,InventoryRowKey b){return a.kind==b.kind&&a.id==b.id&&a.resource==b.resource;}
struct InventoryRow {
    InventoryRowKey key{};uint64_t quantity{},identity{};
    uint32_t resource{inventory_no_item},slot{UINT32_MAX},durability{},maximum{};
    // Physical rows: canonical source identity, actual section
    // capacity and mass. No mutation API accepts these view fields.
    uint64_t container_identity{},native_revision{};
    double mass_kg{};InventoryCapacity capacity{};StorageGrid grid{};
};
struct InventoryModel {
    ecs::EcsEntity owner{},target{};
    uint64_t owner_identity{},target_identity{},inventory_revision{},revision{1};
    InventoryTotals totals{};
    InventoryRow *rows{};uint32_t count{},capacity{},carried_count{};
    ResourceAmount *stacks{};uint32_t stack_capacity{};
    ItemInstanceView *instances{};uint32_t instance_capacity{};
    const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
    bool physical{};double body_lift_kg{};
};
bool inventory_model_access(const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity target);
void inventory_model_destroy(InventoryModel &);
bool inventory_model_refresh(InventoryModel &,const MatchRuntime &,ecs::EcsEntity owner,ecs::EcsEntity target);
const InventoryRow *inventory_model_find(const InventoryModel &,InventoryRowKey);
enum class InventoryAction:uint8_t {none,equip,unequip};
InventoryAction inventory_model_action(const InventoryModel &,const MatchRuntime &,InventoryRowKey item,InventoryRowKey slot);
InventoryStatus inventory_model_execute(const InventoryModel &,MatchRuntime &,InventoryRowKey item,InventoryRowKey slot,InventoryAction expected);
// Optimistic gesture scope, invalidated by every committed inventory change,
// including fill/empty ABA with identical visible contents.
struct InventoryDragScope {uint64_t owner{},target{},revision{};};
bool inventory_model_live_revision(const InventoryModel &,const MatchRuntime &,uint64_t *);
InventoryDragScope inventory_model_drag_scope(const InventoryModel &);
InventoryAction inventory_model_drag_action(const InventoryModel &,const MatchRuntime &,InventoryDragScope,InventoryRowKey source,InventoryRowKey destination);
InventoryStatus inventory_model_drag_execute(const InventoryModel &,MatchRuntime &,InventoryDragScope,InventoryRowKey source,InventoryRowKey destination);

}
}
