#pragma once
#include "client/ui/inventory_model.hpp"
#include "veingine/ui/tree.hpp"
namespace veingine::examples::veinbash::client {
struct Client;
// Common physical drag source; target tags distinguish actual slot, grid
// cells, exact stack/instance and vicinity. Never sent to simulation/wire.
enum class PhysicalDragToken:uint64_t {source=8,cell,stack,instance,slot,vicinity,storage};
inline ui::DragToken physical_slot_source(uint64_t body,uint32_t slot,uint64_t revision){
    return {uint64_t(PhysicalDragToken::source),{body,slot},revision};
}
inline ui::DragToken physical_slot_target(uint64_t body,uint32_t slot,uint64_t revision){
    return {uint64_t(PhysicalDragToken::slot),{body,slot},revision};
}
inline ui::DragToken physical_ground_source(const InventoryModel &m,const InventoryRow &r){
    return {uint64_t(PhysicalDragToken::source),{r.identity,r.native_revision},m.inventory_revision};
}
inline ui::DragToken physical_corpse_source(const InventoryModel &m,const InventoryRow &r){
    return {uint64_t(PhysicalDragToken::source),{r.container_identity,r.slot},r.native_revision,m.inventory_revision};
}
inline ui::DragToken physical_storage_token(const InventoryModel &m,const InventoryRow &r){
    return {uint64_t(PhysicalDragToken::storage),{r.container_identity,r.native_revision},m.inventory_revision};
}
inline ui::DragToken physical_vicinity_token(const InventoryModel &m){
    return {uint64_t(PhysicalDragToken::vicinity),{m.target_identity,0},m.inventory_revision};
}
// A vicinity drop chooses a nearby reachable ground point outside the actor
// rather than burying the visible item under its body. The match still owns
// terrain/fog/reach/quantity validation on commit.
bool inventory_vicinity_drop_point(const Client &,const InventoryModel &,float *x,float *z);
void inventory_vicinity_target(const Client &,const InventoryModel &,ui::DropTarget &);
void inventory_vicinity_bind(const Client &,const InventoryModel &,const InventoryRow &,ui::DragSource &,ui::DropTarget &,const ui::ImageNode &);
bool inventory_vicinity_gesture(Client &,const InventoryModel &,const ui::UiDragDrop &,const InventoryRow *source,const InventoryRow *target,InventoryStatus *,bool commit);
}
