#pragma once
#include "simulation/economy/inventory.hpp"
namespace veingine::examples::veinbash {
// Private cold adapter boundary. Native handles and ordinal keys never reach disk.
enum InventorySaveKind : uint32_t { save_container=1,save_stack,save_reservation,save_instance,save_deposit,save_grip,save_ground_instance,save_ground_stack,save_grid_clock,save_grid_stack,save_grid_instance };
struct InventorySaveNative {
    ecs::EcsEntity subject{},item{};
    InventorySaveKind kind{};
    uint32_t resource{inventory_no_item},slot_or_tool{inventory_no_item};
    uint64_t quantity{};
    uint64_t stack_identity{};StoragePlacement placement{};
};
using InventorySaveVisit=bool (*)(void *,const InventorySaveNative &);
bool inventory_save_visit(const InventoryLedger *,const World &,InventorySaveVisit,void *);
bool inventory_save_restore(InventoryLedger *,const World &,InventorySaveNative *,uint32_t count);
}
