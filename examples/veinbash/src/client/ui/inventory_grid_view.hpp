#pragma once
#include "client/ui/inventory_model.hpp"
#include "veingine/ui/tree.hpp"
namespace veingine::examples::veinbash::client {
struct Client;
struct InventoryGridView;
// A value-only exact native request; no view row or ECS UI handle survives the dialog.
struct InventoryGridQuantity {
    uint64_t owner{},actor{},source{},destination{},stack{},merge{},maximum{};
    InventoryGridTransferGesture scope{};StoragePlacement placement{};uint32_t resource{};
};
InventoryStatus inventory_grid_quantity_execute(Client &,const InventoryModel &,const InventoryGridQuantity &,uint64_t,InventoryGridMode);
bool inventory_grid_quantity_capture(InventoryGridView *,Client &,const InventoryModel &,const ui::UiDragDrop &,InventoryGridQuantity *,InventoryStatus *);
struct InventoryGridBudget {uint32_t panes{},cells{},nodes{};};
bool inventory_grid_view_budget(const Client &,InventoryGridBudget *);
InventoryGridView *inventory_grid_view_create(Client &,ecs::EcsWorld *,const ui::UiComponents &,ecs::EcsEntity parent,InventoryGridBudget);
void inventory_grid_view_destroy(InventoryGridView *);
bool inventory_grid_view_reset(InventoryGridView *);
bool inventory_grid_view_refresh(InventoryGridView *,Client &,const InventoryModel &,InventoryRowKey selection);
bool inventory_grid_view_layout(InventoryGridView *,Client &,float available_width,float available_height);
uint64_t inventory_grid_view_selected(const InventoryGridView *);
ecs::EcsEntity inventory_grid_view_scrollbar(const InventoryGridView *);
bool inventory_grid_view_bind_slot(const InventoryGridView *,Client &,const InventoryModel &,const InventoryRow &,ui::DragSource &,ui::DropTarget &,const ui::ImageNode &);
// Actual computed retained geometry for diagnostics/accessibility, not a
// gameplay coordinate or a fabricated placement.
bool inventory_grid_view_scroll_point(const InventoryGridView *,ui::UiPoint *);
bool inventory_grid_view_point(const InventoryGridView *,bool stack,bool instance,uint64_t id,ui::UiPoint *,uint64_t bag=0);
bool inventory_grid_view_rotate(InventoryGridView *,const Client &,const InventoryModel &,ui::UiDragView,const InventoryRow *source_grip);
bool inventory_grid_view_highlight(InventoryGridView *,Client &,const InventoryModel &,ui::UiDragView,const InventoryRow *source_grip,const InventoryRow *target_grip,InventoryStatus *,bool quantity=false);
bool inventory_grid_view_execute(InventoryGridView *,Client &,const InventoryModel &,const ui::UiDragDrop &,const InventoryRow *source_grip,const InventoryRow *target_grip,InventoryStatus *);
}
